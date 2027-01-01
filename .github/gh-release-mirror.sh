#!/usr/bin/env bash
# Mirror the public releases of git.rfa.cz/tth-pub/meshcore-tth to the GitHub
# fork's Releases (TeTeHacko/MeshCore-TTH), called by pub-release.yml after
# each release. git.rfa.cz stays the primary source: auto-OTA, the docs and
# the release notes' links point there, and integrity rests on the signed
# SHA256SUMS, not on the host.
#
# Converges instead of copying "the one new release": every run brings the
# newest $KEEP releases of Gitea over -- creates what is missing, uploads
# assets a failed run left out, replaces a SHA256SUMS(.sig) that changed
# (tth-pub/fw-signing adds the .blsigned.zip packages after the release) -- so a GitHub outage is mended by the next
# run. GitHub is the ARCHIVE: Gitea keeps $KEEP, GitHub the newest $GH_KEEP
# (older ones are deleted, their tags stay), so an older build stays
# downloadable for a rollback over USB/BLE. Their notes' links to Gitea
# release pages die with Gitea's pruning; the mirror header links the list.
#
# A release is created only once GitHub has its tag (the export pushes the
# release tags with branch `tth` in tth-upstream-sync.yml); until then it is
# skipped with a warning and the next run picks it up.
#
#   GH_TOKEN=... .github/gh-release-mirror.sh            # mirror
#   .github/gh-release-mirror.sh --dry-run               # print the plan only (no token needed)
#
# env: GH_TOKEN (fine-grained, Contents: write on GH_REPO), GITEA (default
# https://git.rfa.cz), SRC_REPO (tth-pub/meshcore-tth), GH_REPO
# (TeTeHacko/MeshCore-TTH), KEEP (30, as pub-release.yml; the weekly anchors
# it also keeps are not mirrored), GH_KEEP (60).
set -euo pipefail

case "${1:-}" in
-h | --help)
	sed -n '2,/^set -euo/p' "$0" | sed '$d; s/^# \{0,1\}//'
	exit 0
	;;
--dry-run) DRY=1 ;;
"") DRY=0 ;;
*)
	echo "usage: $0 [--dry-run]" >&2
	exit 2
	;;
esac

GITEA=${GITEA:-https://git.rfa.cz}
SRC_REPO=${SRC_REPO:-tth-pub/meshcore-tth}
GH_REPO=${GH_REPO:-TeTeHacko/MeshCore-TTH}
KEEP=${KEEP:-30}
GH_KEEP=${GH_KEEP:-60}
src="$GITEA/api/v1/repos/$SRC_REPO"
gh="https://api.github.com/repos/$GH_REPO"
up="https://uploads.github.com/repos/$GH_REPO"
if [ "$DRY" = 0 ] && [ -z "${GH_TOKEN:-}" ]; then
	echo "GH_TOKEN not set: nothing mirrored" >&2
	exit 0
fi

# GitHub API call; the token goes through --config on stdin, never argv.
# With -f a failed call prints GitHub's own message (the JSON body, never the
# request) and fails: a bare "403" does not say whether a permission, a rule or
# a rate limit refused it.
ghapi() {
	local auth="" fail=0 code body
	[ -n "${GH_TOKEN:-}" ] && auth="header = \"Authorization: Bearer $GH_TOKEN\""
	if [ "${1:-}" = -f ]; then
		fail=1
		shift
	fi
	body=$(mktemp)
	code=$(curl -sS --retry 3 --config - -H 'Accept: application/vnd.github+json' \
		-H 'X-GitHub-Api-Version: 2022-11-28' -o "$body" -w '%{http_code}' "$@" <<<"$auth") || code=000
	if [ "$fail" = 1 ] && [ "$code" -ge 400 ]; then
		echo "GitHub API ${code}: $(head -c 600 "$body")" >&2
		rm -f "$body"
		return 22
	fi
	cat "$body"
	rm -f "$body"
}
enc() { jq -rn --arg s "$1" '$s|@uri'; }

tmp=$(mktemp -d)
trap 'rm -rf "$tmp"' EXIT

# newest $KEEP of ours on Gitea, oldest first (GitHub orders by creation)
curl -sSf --retry 3 "$src/releases?limit=50" |
	jq -c --argjson k "$KEEP" 'map(select(.tag_name | startswith("tth-") or test("[+]tth[.]")))
		| sort_by(.created_at) | reverse | .[:$k] | reverse | .[]' >"$tmp/src.jsonl"
newest=$(tail -1 "$tmp/src.jsonl" | jq -r .tag_name)
ghapi -f "$gh/releases?per_page=100" | jq -c '.[]' >"$tmp/gh.jsonl"

while read -r rel; do
	tag=$(jq -r .tag_name <<<"$rel")
	ghrel=$(jq -c --arg t "$tag" 'select(.tag_name == $t)' "$tmp/gh.jsonl")
	if [ -z "$ghrel" ]; then
		# The release goes on the TAG the export pushed to the fork. A target_commitish
		# is not sent: for a commit only a tag reaches (the public history before the
		# rewrite of 3. 12. 2026) GitHub answers 404 even though the commit is there.
		if ! ghapi -f "$gh/git/ref/tags/$(enc "$tag")" >/dev/null 2>&1; then
			echo "::warning::$tag: tag not on GitHub yet (the export pushes it), next run"
			continue
		fi
		echo "create $tag"
		[ "$DRY" = 1 ] && continue
		body=$(
			echo "> **Zrcadlo** · mirror of $GITEA/$SRC_REPO/releases -- primární zdroj (auto-OTA,"
			echo "> podpisy \`SHA256SUMS\`) je git.rfa.cz; tam drží posledních $KEEP vydání, tady $GH_KEEP."
			echo
			jq -r .body <<<"$rel"
		)
		latest=false
		[ "$tag" = "$newest" ] && latest=true
		jq -n --arg t "$tag" --arg n "$(jq -r .name <<<"$rel")" --arg b "$body" --arg l "$latest" \
			'{tag_name: $t, name: $n, body: $b, make_latest: $l}' >"$tmp/new.json"
		ghrel=$(ghapi -f -X POST -H 'Content-Type: application/json' --data-binary "@$tmp/new.json" "$gh/releases")
	fi
	id=$(jq -r .id <<<"$ghrel")
	have=$(jq -r '.assets[]? | (.label // "" | select(. != "")) // .name' <<<"$ghrel" | sort)
	n=0
	while read -r name url; do
		stale=""
		if grep -qxF "$name" <<<"$have"; then
			case "$name" in SHA256SUMS | SHA256SUMS.sig) ;; *) continue ;; esac
			read -r stale digest ghurl < <(jq -r --arg n "$name" '.assets[]?
				| select(((.label // "" | select(. != "")) // .name) == $n)
				| "\(.id) \(.digest // "-") \(.browser_download_url)"' <<<"$ghrel")
			curl -sSfL --retry 3 -o "$tmp/asset" "$url"
			if [ "$digest" = - ]; then
				curl -sSfL --retry 3 -o "$tmp/ghasset" "$ghurl"
				digest="sha256:$(sha256sum <"$tmp/ghasset" | cut -d' ' -f1)"
			fi
			[ "$digest" = "sha256:$(sha256sum <"$tmp/asset" | cut -d' ' -f1)" ] && continue
		fi
		n=$((n + 1))
		[ "$DRY" = 1 ] && continue
		[ -n "$stale" ] && ghapi -f -X DELETE "$gh/releases/assets/$stale" >/dev/null
		curl -sSfL --retry 3 -o "$tmp/asset" "$url"
		ghapi -f -X POST -H 'Content-Type: application/octet-stream' --data-binary "@$tmp/asset" \
			"$up/releases/$id/assets?name=$(enc "$name")&label=$(enc "$name")" >/dev/null
	done < <(jq -r '.assets[] | "\(.name) \(.browser_download_url)"' <<<"$rel")
	[ "$n" = 0 ] || echo "$tag: $n asset(s) $([ "$DRY" = 1 ] && echo "to upload" || echo uploaded)"
done <"$tmp/src.jsonl"

# the archive keeps the newest $GH_KEEP (the tags stay, like the export's)
[ "$DRY" = 1 ] || ghapi -f "$gh/releases?per_page=100" | jq -c '.[]' >"$tmp/gh.jsonl"
jq -sr --argjson k "$GH_KEEP" 'map(select(.tag_name | startswith("tth-") or test("[+]tth[.]")))
	| sort_by(.created_at) | reverse | .[$k:][] | "\(.id) \(.tag_name)"' "$tmp/gh.jsonl" |
	while read -r id tag; do
		echo "prune $tag"
		[ "$DRY" = 1 ] || ghapi -f -X DELETE "$gh/releases/$id" >/dev/null
	done
