#!/usr/bin/env python3
# SPDX-License-Identifier: MIT
"""stack_check.py: fail an nRF52 build whose main loop could run out of its stack.

The Adafruit core runs setup() and loop() in one FreeRTOS task with a 4096 B
stack (LOOP_STACK_SZ). Nothing stops an overflow: the FreeRTOS hook is empty in
a release build, so the bytes below the stack are overwritten and the node
misbehaves later, somewhere else.

This reads the finished ELF (objdump), adds up the frames along every call chain
from loop_task() and compares the deepest one with

  LOOP_STACK_SZ - 208 (an interrupt and a task switch with FPU registers) - 256 (reserve)

Calls through a pointer are not in the disassembly. Those that matter are listed
in EDGES by method name; the reserve is for the rest (display drivers, RadioLib).
A function that calls itself, directly or through others (littlefs), is counted once
in a chain; the result does not depend on the order of the functions in the image.
Test: .tth/tools/test_stack_check.py

As a PlatformIO script ([nrf52_base] extra_scripts) it runs after linking and
fails the build. By hand:

  tools/stack_check.py .pio/build/<env>/firmware.elf            # verdict
  tools/stack_check.py --worst 5 .pio/build/<env>/firmware.elf  # the deepest chains
"""

# ruff: noqa: F821
# mypy: disable-error-code="name-defined"
from __future__ import annotations

import argparse
import glob
import os
import re
import subprocess
import sys

ROOT = "loop_task"
MUST_REACH = r"mesh::Mesh::onRecvPacket$"  # else EDGES no longer match the sources
LOOP_STACK = 4096  # bytes; the PlatformIO script reads it from the core
SWITCH = 208  # exception frame 108 + s16-s31, r4-r11, lr pushed by PendSV
RESERVE = 256
MAX_CYCLE = 12  # functions calling each other in a circle: up to here every way through is
# tried (littlefs has 3), a bigger circle is counted whole, never too little

# (caller, callee) of calls through a vtable or a function pointer; names without
# arguments, regular expressions, searched
EDGES = [
    (r"Dispatcher::checkRecv$", r"::onRecvPacket$"),
    (
        r"::onRecvPacket$",
        r"::(on(PeerData|PeerPath|AnonData|Advert|ControlData|GroupData|RawData|Trace|Ack|Path)Recv"
        + r"|allowPacketForward|filterRecvFloodPacket)$",
    ),
    (r"BaseChatMesh::onAdvertRecv$", r"::(onDiscoveredContact|putBlobByKey|getBlobByKey)$"),
    (
        r"BaseChatMesh::onPeerDataRecv$",
        r"::(onMessageRecv|onCLICommandRecv|onCommandDataRecv|onSignedMessageRecv|onContactResponse|onContactRequest)$",
    ),
    (r"BaseChatMesh::onGroupDataRecv$", r"::(onChannelMessageRecv|onChannelDataRecv)$"),
    (r"CommonCLI::savePrefs$", r"::savePrefs$"),
    (
        r"CommonCLI::(handleCommand|handleSetCmd|handleGetCmd)$",
        r"::(savePrefs|saveIdentity|format\w+Reply|setSettingValue|scanI2C)$",
    ),
    (r"::handleRequest$", r"::querySensors$"),
    (r"^loop$", r"UITask::loop$"),
    # lfs_bd_* and lfs_cache_*, or whatever they are inlined into. Those listed only
    # read (littlefs 1.7), lfs_crc() does not even do that.
    (r"^lfs_(?!crc$)", r"^_internal_flash_read$"),
    (
        r"^lfs_(?!(crc|cache_(read|cmp|crc)|bd_(read|cmp|crc)|dir_(fetch|find|next)|moved|pred|parent|traverse"
        + r"|ctz_(find|traverse))(\.|$))",
        r"^_internal_flash_(prog|erase|sync)$",
    ),
    # journaled_*: the page journal of our core, fal_* without it
    (r"^flash_cache_(read|write)$", r"^fal_read$"),
    (r"^flash_cache_(write|flush)$", r"^(fal_(program|erase|verify)|journaled_(erase|program))$"),
]

# assert() does not return, its printf is no part of the loop; journal_recover() does
# its work once, on the first access to the flash: InternalFS.begin() in setup()
NOT_IN_LOOP = ("__assert_func", "journal_recover")


class Func:
    def __init__(self, name: str) -> None:
        self.name = name
        self.frame = 0
        self.calls: set[int] = set()


def bare(name: str) -> str:
    """`a::b(int) const` -> `a::b`; an operator() or a lambda stays as it is."""
    return name if "{lambda" in name or "operator" in name else name.split("(")[0]


def reg_bytes(args: str) -> int:
    n = 0
    m = re.search(r"\{(.*)\}", args)
    for r in (m[1] if m else "").split(","):
        r = r.strip()
        lo, _, hi = r.partition("-")
        n += (int(hi[1:]) - int(lo[1:]) + 1 if hi else 1) * (8 if r.startswith("d") else 4)
    return n


def parse(lines: list[str]) -> dict[int, Func]:
    funcs: dict[int, Func] = {}
    cur: Func | None = None
    for line in lines:
        m = re.match(r"^([0-9a-f]{8}) <(.*)>:$", line)
        if m:
            cur = funcs[int(m[1], 16)] = Func(m[2])
            continue
        m = re.match(r"^\s+[0-9a-f]+:\s+(\S+)\s*(.*)$", line)
        if not m or cur is None:
            continue
        op, args = m[1], m[2]
        if op.startswith("push") or op == "vpush" or (op.startswith("stmdb") and args.startswith("sp!")):
            cur.frame += reg_bytes(args)
        elif s := re.match(r"sub(?:\.w|w)? sp, (?:sp, )?#(\d+)|str\S* .*\[sp, #-(\d+)\]!", f"{op} {args}"):
            cur.frame += int(s[1] or s[2])
        elif op.startswith(("b", "cbz", "cbnz")) and (s := re.search(r"([0-9a-f]+) <", args)):
            cur.calls.add(int(s[1], 16))  # calls, and jumps out of the function (tail calls)
    for start, f in funcs.items():
        # only whole functions
        f.calls = {c for c in f.calls if c in funcs and c != start and funcs[c].name not in NOT_IN_LOOP}
    names = {a: bare(f.name) for a, f in funcs.items()}
    for caller, callee in EDGES:
        targets = {a for a, n in names.items() if re.search(callee, n)}
        for a, n in names.items():
            if re.search(caller, n):
                funcs[a].calls |= targets - {a}
    return funcs


def cycles(funcs: dict[int, Func], start: int, skip: set[int]) -> dict[int, frozenset[int]]:
    """Every function reachable from start -> those it is in a call cycle with, itself
    included (Tarjan's strongly connected components)."""
    index: dict[int, int] = {}
    low: dict[int, int] = {}
    stack: list[int] = []
    group: dict[int, frozenset[int]] = {}

    def visit(a: int) -> None:
        index[a] = low[a] = len(index)
        stack.append(a)
        for c in funcs[a].calls - skip:
            if c not in index:
                visit(c)
                low[a] = min(low[a], low[c])
            elif c not in group:
                low[a] = min(low[a], index[c])
        if low[a] == index[a]:
            at = stack.index(a)
            members = frozenset(stack[at:])
            del stack[at:]
            for m in members:
                group[m] = members

    visit(start)
    return group


def deepest(funcs: dict[int, Func], start: int, skip: set[int]) -> tuple[int, list[int]]:
    """The most expensive chain from start, no function in it twice. A depth is remembered
    only together with what it was computed for: the functions of the cycle already on the
    chain. Without them it depended on where the cycle was entered first, that is on the
    order of the functions in the image, and could come out too low."""
    group = cycles(funcs, start, skip)
    memo: dict[tuple[int, frozenset[int]], tuple[int, list[int]]] = {}

    def walk(a: int, used: frozenset[int]) -> tuple[int, list[int]]:
        """used: functions of a's cycle that are on the chain above it"""
        if (a, used) in memo:
            return memo[a, used]
        members = group[a]
        best: tuple[int, list[int]] = (0, [])
        if len(members) > MAX_CYCLE:
            # too many ways through: all of it once, then the deepest way out
            for c in set().union(*(funcs[m].calls for m in members)) - members - skip:
                best = max(best, walk(c, frozenset()))
            rest = sorted(members - {a})
            best = (best[0] + sum(funcs[m].frame for m in rest), [*rest, *best[1]])
        else:
            for c in funcs[a].calls - skip - used:
                best = max(best, walk(c, used | {a} if c in members else frozenset()))
        memo[a, used] = (funcs[a].frame + best[0], [a, *best[1]])
        return memo[a, used]

    return walk(start, frozenset())


def reaches(funcs: dict[int, Func], start: int, pattern: str) -> bool:
    todo, seen = [start], {start}
    while todo:
        a = todo.pop()
        if re.search(pattern, bare(funcs[a].name)):
            return True
        todo += funcs[a].calls - seen
        seen |= funcs[a].calls
    return False


def check(elf: str, objdump: str, stack: int = LOOP_STACK, worst: int = 1) -> int:
    sys.setrecursionlimit(20000)
    out = subprocess.run(
        [objdump, "-d", "-C", "--no-show-raw-insn", elf], check=True, capture_output=True, text=True
    ).stdout
    funcs = parse(out.splitlines())
    roots = [a for a, f in funcs.items() if bare(f.name) == ROOT]
    if len(roots) != 1 or not reaches(funcs, roots[0], MUST_REACH):
        print(f"stack_check: {ROOT} -> {MUST_REACH} not found in {elf}: the check no longer fits the code")
        return 2
    limit = stack - SWITCH - RESERVE
    skip: set[int] = set()
    top = 0
    for i in range(worst):
        depth, chain = deepest(funcs, roots[0], skip)
        top = max(top, depth)
        if i or worst > 1 or depth > limit:
            print(f"  {depth} B: " + " > ".join(f"{bare(funcs[a].name)} {funcs[a].frame}" for a in chain))
        skip.add(max(chain[1:], key=lambda a: funcs[a].frame))  # next: the deepest one without its biggest frame
    verdict = "OK" if top <= limit else "FAILED"
    print(f"stack_check: loop task needs {top} B, limit {limit} of {stack} B: {verdict}")
    return 0 if top <= limit else 1


def find_objdump() -> str:
    core = os.environ.get("PLATFORMIO_CORE_DIR", os.path.expanduser("~/.platformio"))
    found = glob.glob(f"{core}/packages/toolchain-gccarmnoneeabi*/bin/arm-none-eabi-objdump")
    return found[0] if found else "arm-none-eabi-objdump"


def main() -> int:
    ap = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    ap.add_argument("elf", help="firmware.elf of an nRF52 build")
    ap.add_argument("--worst", type=int, default=1, metavar="N", help="print the N deepest chains")
    ap.add_argument(
        "--stack", type=int, default=LOOP_STACK, help="stack of the loop task in bytes (default %(default)s)"
    )
    ap.add_argument("--objdump", default=find_objdump(), help="default: the toolchain of PlatformIO")
    a = ap.parse_args()
    return check(a.elf, a.objdump, a.stack, a.worst)


if __name__ == "__main__":
    sys.exit(main())
elif "Import" in globals():  # PlatformIO (SCons)
    Import("env")

    def _post_link(target, source, env):  # type: ignore[no-untyped-def]
        core = env.PioPlatform().get_package_dir("framework-arduinoadafruitnrf52")
        with open(os.path.join(core, "cores", "nRF5", "main.cpp")) as f:
            m = re.search(r"#define\s+LOOP_STACK_SZ\s+\((\d+)\s*\*\s*(\d+)\)", f.read())
        if not m:
            print("stack_check: LOOP_STACK_SZ not found in the core")
            return 2
        objdump = env.subst("$OBJCOPY").replace("objcopy", "objdump")
        objdump = env.WhereIs(objdump) or objdump
        return check(str(target[0]), objdump, int(m[1]) * int(m[2]) * 4)

    env.AddPostAction("$BUILD_DIR/${PROGNAME}.elf", _post_link)
