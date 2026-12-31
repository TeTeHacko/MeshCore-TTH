#include "NodeMaintenance.h"
#include "PwrArgs.h"
#ifdef FW_ROLLBACK
#include "FwTrial.h"
#endif

// CUSTOM (TeTeHacko): moved out of examples/simple_repeater/main.cpp (4. 11. 2026),
// history included.

#define RADIO_SILENCE_FILE "/rsilence"

#ifndef RADIO_TXSTALL_MIN
#define RADIO_TXSTALL_MIN 15
#endif

#if defined(NRF52_PLATFORM)
extern "C" {
  void enterUf2Dfu(void);
  void enterSerialDfu(void);
  void enterOTADfu(void);
  extern uint32_t g_hardfault_record[4];   // NRF52Board.cpp, .noinit: magic, pc, lr, psr
}
#endif

// Why did this board last restart? The core latches NRF_POWER->RESETREAS in
// init() before clearing it, and it is the only thing that distinguishes
// "somebody typed `dfu`" from "the CPU locked up" or "the power went away" after
// the fact -- the hole hit while chasing boards that vanished from USB after `dfu`.
// The hardfault record is saved by the patched HardFault_Handler (framework
// debug.cpp) in g_hardfault_record, .noinit (NRF52Board.cpp) -- the old fixed
// 0x2003FFF0 at the end of RAM was where the bootloader's stack lands on reset.
void NodeMaintenance::printBootDiag() {
#if defined(NRF52_PLATFORM)
  uint32_t rr = readResetReason();
  _reset_reason = rr;
  // The build epoch belongs next to it: it is what the clock comes up at when
  // nothing else sets it, so without it printed you cannot tell "fell back to
  // the build epoch" from "restored something" -- and comparing against the
  // epoch of a DIFFERENT build of the same tree invents discrepancies that are
  // not there. Cost one wrong conclusion here.
  Serial.printf("boot: FIRMWARE_BUILD_EPOCH=%lu\n", (unsigned long) FIRMWARE_BUILD_EPOCH);
  Serial.printf("boot: RESETREAS=0x%08lX%s%s%s%s%s\n", (unsigned long)rr,
                rr == 0      ? " (none set = power-on/brownout: power was removed)" : "",
                (rr & 0x01)  ? " RESETPIN" : "",
                (rr & 0x02)  ? " WATCHDOG" : "",
                (rr & 0x04)  ? " SREQ(sw reset, e.g. `dfu`/`reboot`)" : "",
                (rr & 0x08)  ? " LOCKUP(!)" : "");

  volatile uint32_t* hf = g_hardfault_record;
  if (hf[0] == 0xFA010DEB) {
    _hardfault[0] = hf[1]; _hardfault[1] = hf[2]; _hardfault[2] = hf[3];
    _hardfault_seen = true;
    Serial.printf("!!! HARDFAULT before last reboot: PC=%08lX LR=%08lX PSR=%08lX\n",
                  (unsigned long)hf[1], (unsigned long)hf[2], (unsigned long)hf[3]);
    hf[0] = 0;   // printed once; `get boot` keeps it until the next reset
  }
#endif
}

// --- radio silence watchdog (#6), see RadioSilenceWatchdog.h ----------------
// Reboots it caused and the threshold backoff survive power loss in a small file,
// written only right before such a reboot and once when the radio proves itself.

// Small state files (silence backoff, pwr guard, pwr save) are rewritten in
// place on the nodes that brown out the most: remove() + open() would leave
// no file at all if power dies in between, and the node would come back on
// build defaults (a lost bootlock on a solar mast). On Adafruit LittleFS write
// a temp file and rename() it over the old one -- littlefs renames atomically.
static bool writeStateFile(FILESYSTEM* fs, const char* path, const void* data, size_t len) {
  if (!fs) return false;
#if defined(NRF52_PLATFORM) || defined(STM32_PLATFORM)
  char tmp[24];
  if (snprintf(tmp, sizeof(tmp), "%s.tmp", path) >= (int) sizeof(tmp)) return false;
  fs->remove(tmp);
  File f = fs->open(tmp, FILE_O_WRITE);
  if (!f) return false;
  bool ok = f.write((const uint8_t*) data, len) == len;
  f.close();
  if (!ok || !fs->rename(tmp, path)) {
    fs->remove(tmp);
    return false;
  }
  return true;
#else
#if defined(RP2040_PLATFORM)
  File f = fs->open(path, "w");
#else
  File f = fs->open(path, "w", true);
#endif
  if (!f) return false;
  bool ok = f.write((const uint8_t*) data, len) == len;
  f.close();
  return ok;
#endif
}

void NodeMaintenance::silenceLoad(uint8_t* backoff) {
  *backoff = 0;
  if (!_fs || !_fs->exists(RADIO_SILENCE_FILE)) return;
#if defined(RP2040_PLATFORM)
  File f = _fs->open(RADIO_SILENCE_FILE, "r");
#else
  File f = _fs->open(RADIO_SILENCE_FILE);
#endif
  if (!f) return;
  if (f.read((uint8_t*)&_silence_reboots, sizeof(_silence_reboots)) != sizeof(_silence_reboots)) {
    _silence_reboots = 0;
  }
  if (f.read(backoff, 1) != 1) *backoff = 0;
  f.close();
}

void NodeMaintenance::silenceSave(uint8_t backoff) {
  uint8_t buf[sizeof(_silence_reboots) + 1];
  memcpy(buf, &_silence_reboots, sizeof(_silence_reboots));
  buf[sizeof(_silence_reboots)] = backoff;
  writeStateFile(_fs, RADIO_SILENCE_FILE, buf, sizeof(buf));
}

void NodeMaintenance::begin(FILESYSTEM* fs, NodePrefs* prefs, CommonCLICallbacks* callbacks) {
  _fs = fs;
  _prefs = prefs;
  _callbacks = callbacks;
  pwrBegin();   // first: below the bootlock nothing else should run
  uint8_t backoff;
  silenceLoad(&backoff);
  _silence.begin(millis(), radioActivity(), backoff);
  _silence.setMinutes(_prefs->radio_silence_min);
  _txstall.begin(millis(), _radio.getPacketsSent(), 0);
  _txstall.setMinutes(RADIO_TXSTALL_MIN);
  Serial.printf("boot: radio silence watchdog %u min, reboots %lu, backoff x%u\n",
                (unsigned) _silence.minutes(), (unsigned long) _silence_reboots,
                (unsigned) (1u << _silence.backoff()));
}

void NodeMaintenance::loop(int tx_queued, int tx_due, uint16_t err_flags,
                           unsigned long tx_budget_ms, long next_tx_ms, uint32_t tx_expired) {
  dfuTick();
  pwrTick();
  txStallTick(tx_queued, tx_due, err_flags, tx_budget_ms, next_tx_ms, tx_expired);
#ifdef FW_OTA
#ifdef ESP32_PLATFORM
  FwEsp32::tick(_radio.isInRecvMode());
#endif
#ifdef FW_ROLLBACK
  FwTrial::tick(_radio.isInRecvMode());
#endif
  _fw.loop();
#endif
  switch (_silence.poll(millis(), radioActivity())) {
    case RadioSilenceWatchdog::KICK_RX:
      Serial.printf("radio silence: nothing received for %lu min, re-arming RX\n",
                    (unsigned long) (_silence.quietMs(millis()) / 60000));
      _radio.kickRx();
      break;
    case RadioSilenceWatchdog::REBOOT:
      Serial.printf("radio silence: still nothing after %lu min, rebooting\n",
                    (unsigned long) (_silence.quietMs(millis()) / 60000));
      _silence_reboots++;
      silenceSave(_silence.nextBackoff());
      delay(100);   // let the line out
      _board.reboot();
      break;
    default:
      break;
  }
  if (_silence.takeBackoffCleared()) silenceSave(0);
}

// --- TX stall watchdog ----------------------------------------------------------
// The other half of the silence watchdog: a node that hears fine but no longer
// transmits. mast-three, 14. 11. 2026, during an rxps trial: `sent` frozen for 6+
// hours with the outbound queue full (32), RX counting, no tx_start_fail, no
// tx_timeout, no CAD timeout -- so no adverts, no replies, no admin login over
// the mesh, and nothing the silence watchdog could see. `rxps off` did not bring
// TX back, a reboot did. The cause is not known, so this keys on the symptom:
// packets waiting while the sent counter does not move. Never normal -- the
// longest legitimate holds (airtime budget, CAD retries) are seconds.
// Same staging as the silence watchdog: re-arm the radio (clears latched IRQ
// flags), then reboot. No persisted backoff: a node that cannot send is useless
// either way, and the queue-length/due numbers in the log say where it hung.
void NodeMaintenance::txStallTick(int tx_queued, int tx_due, uint16_t err_flags,
                                  unsigned long tx_budget_ms, long next_tx_ms, uint32_t tx_expired) {
  _tx_queued = tx_queued;
  _tx_due = tx_due;
  uint32_t now = millis();
  _tx_waiting = _txwait.poll(now, tx_queued, tx_expired, _radio.getPacketsSent());
  if (!_tx_waiting) {   // nothing waiting (or not reported): nothing can stall
    _txstall.begin(now, _radio.getPacketsSent(), 0);
    return;
  }
  switch (_txstall.poll(now, _radio.getPacketsSent())) {
    case RadioSilenceWatchdog::KICK_RX:
      Serial.printf("tx stall: %d queued (%d due), err=0x%02x budget=%lu next=%ldms, nothing sent for %lu min, re-arming radio\n",
                    tx_queued, tx_due, (unsigned) err_flags, tx_budget_ms, next_tx_ms,
                    (unsigned long) (_txstall.quietMs(now) / 60000));
      _radio.kickRx();
      break;
    case RadioSilenceWatchdog::REBOOT:
      Serial.printf("tx stall: %d queued (%d due), err=0x%02x budget=%lu next=%ldms, still nothing sent after %lu min, rebooting\n",
                    tx_queued, tx_due, (unsigned) err_flags, tx_budget_ms, next_tx_ms,
                    (unsigned long) (_txstall.quietMs(now) / 60000));
      _silence_reboots++;
      silenceSave(_silence.backoff());
      delay(100);   // let the line out
      _board.reboot();
      break;
    default:
      break;
  }
}

bool NodeMaintenance::txStallCommand(const char* command, char* reply) {
  if (strcmp(command, "get radio.txstall") == 0) {
    if (_tx_queued < 0) {
      strcpy(reply, "> n/a (this role does not report its queue)");
    } else if (_txstall.minutes() == 0) {
      strcpy(reply, "> off");
    } else {
      sprintf(reply, "> %u min, queued %d (due %d), no TX for %lu min, stage %u",
              (unsigned) _txstall.minutes(), _tx_queued, _tx_due,
              _tx_waiting ? (unsigned long) (_txstall.quietMs(millis()) / 60000) : 0UL,
              (unsigned) _txstall.stage());
    }
    return true;
  }
  if (memcmp(command, "set radio.txstall ", 18) == 0) {
    const char* arg = &command[18];
    bool numeric = *arg != 0 && strspn(arg, "0123456789") == strlen(arg);
    int m = strcmp(arg, "off") == 0 ? 0 : (numeric ? atoi(arg) : -1);
    if (m < 0 || m > RadioSilenceWatchdog::MAX_MINUTES) {
      sprintf(reply, "ERR - minutes 0..%u (0/off = disabled)", (unsigned) RadioSilenceWatchdog::MAX_MINUTES);
      return true;
    }
    _txstall.setMinutes((uint16_t) m);
    strcpy(reply, "OK (until reboot)");
    return true;
  }
  return false;
}

bool NodeMaintenance::silenceCommand(const char* command, char* reply) {
  if (strcmp(command, "get radio.reboots") == 0) {
    sprintf(reply, "> %lu", (unsigned long) _silence_reboots);
    return true;
  }
  if (strcmp(command, "get radio.silence") == 0) {
    if (_silence.minutes() == 0) {
      strcpy(reply, "> off");
    } else {
      sprintf(reply, "> %u min (now x%u), quiet %lu min, stage %u",
              (unsigned) _silence.minutes(), (unsigned) (1u << _silence.backoff()),
              (unsigned long) (_silence.quietMs(millis()) / 60000), (unsigned) _silence.stage());
    }
    return true;
  }
  if (memcmp(command, "set radio.silence ", 18) == 0) {
    const char* arg = &command[18];
    bool numeric = *arg != 0 && strspn(arg, "0123456789") == strlen(arg);
    int m = strcmp(arg, "off") == 0 ? 0 : (numeric ? atoi(arg) : -1);
    if (m < 0 || m > RadioSilenceWatchdog::MAX_MINUTES) {
      sprintf(reply, "ERR - minutes 0..%u (0/off = disabled)", (unsigned) RadioSilenceWatchdog::MAX_MINUTES);
      return true;
    }
    _prefs->radio_silence_min = (uint16_t) m;
    _callbacks->savePrefs();
    _silence.setMinutes((uint16_t) m);
    strcpy(reply, "OK");
    return true;
  }
  return false;
}

// --- dfu [uf2|serial|ota] ------------------------------------------------------
// Reboot straight into the bootloader, deterministically.
//
// This is what the 1200-baud touch was a bad approximation of. The Adafruit
// bootloader picks its mode from GPREGRET at boot, and the core exposes exactly
// that (cores/nRF5/wiring.c): reset_mcu() writes the magic and calls
// NVIC_SystemReset().
//   uf2    0x57  mass-storage drive, drop a .uf2 on it        <- the usual one
//   serial 0x4e  CDC only, for adafruit-nrfutil; no drive appears
//   ota    0xA8  BLE DFU
// The touch only ever requested the *serial* mode, and on this build it worked
// about half the time: twice it wedged a board out of USB and BLE entirely, with
// no self-recovery (400 s) and no way back but a physical replug. This has no
// such failure mode -- it is the same call the core makes, from a command.
//
// LOCAL ONLY. Over the mesh this would strand a node in a bootloader that waits
// forever, on a mast, with no way back but a visit. sender_timestamp == 0 is the
// same "physically present" test CommonCLI uses for `erase` and `set freq`.

// Deferred so the reply reaches the console first -- the reset never returns.
void NodeMaintenance::dfuTick() {
#if defined(NRF52_PLATFORM)
  if (_dfu_at == 0 || (long)(millis() - _dfu_at) < 0) return;
  _dfu_at = 0;
  // Detach USB before the reset instead of letting the reset
  // yank it out from under the host.
  //
  // Measured 4. 8. 2026: 3 of 8 `dfu` commands left the board dead on USB *and*
  // BLE, recoverable only by a physical replug. The kernel log is unambiguous
  // about what that is and is not:
  //
  //   good:  usb 7-9: USB disconnect  ->  3 s later  idProduct=0045 (bootloader)
  //   bad:   usb 7-6: USB disconnect  ->  nothing, ever
  //
  // CORRECTION, same evening: "no enumeration errors, therefore the board is
  // wedged" was WRONG, and worth leaving here as a warning. The identical
  // signature -- disconnect, then nothing, no errors, port reporting
  // `not attached` -- was later produced on a KNOWN GOOD board purely by
  // toggling the root-hub port's `disable` from the host. So the log tells you
  // the host stopped seeing a device; it does NOT tell you why, and a missing
  // error message is not evidence of a dead board.
  //
  // What is still true: the failure follows resets that happen with USB active,
  // in BOTH directions (app->bootloader and bootloader->app), and a reset via
  // the RESET pin -- the double tap -- has never failed. That is what this
  // change is aimed at, and it is a hypothesis about the transition, not a
  // diagnosis of the chip.
  //
  // reset_mcu() (core wiring.c) disables the SoftDevice and resets with USBD
  // still enabled and possibly mid-transfer. Detaching first drops D+ while the
  // application is still alive and in control, which gives the host an
  // unambiguous disconnect and leaves USBD in a defined state at reset.
  //
  // Honest scope: this removes a class of race, it is NOT yet proven to be the
  // cause -- the failure is intermittent, so only a run of trials can say. The
  // RESETREAS line printed at boot is the other half of the instrument.
  // Dropping the D+ pullup directly rather than through TinyUSBDevice.detach():
  // one register write, no dependency on the USB stack's headers being reachable
  // from here, and it is exactly what detach() does on this chip.
  NRF_USBD->USBPULLUP = 0;
  delay(150);
  if (_dfu_mode == 1)      enterSerialDfu();
  else if (_dfu_mode == 2) enterOTADfu();
  else                     enterUf2Dfu();
#endif
}

bool NodeMaintenance::dfuCommand(uint32_t sender_timestamp, const char* command, char* reply) {
  if (memcmp(command, "dfu", 3) != 0 || (command[3] != 0 && command[3] != ' ')) return false;
#if defined(NRF52_PLATFORM)
  if (sender_timestamp != 0) {
    strcpy(reply, "ERR: dfu is local-only (would strand the node in the bootloader)");
    return true;
  }
  const char* arg = (command[3] == ' ') ? &command[4] : "";
  while (*arg == ' ') arg++;
  if (strcmp(arg, "serial") == 0) {
    strcpy(reply, "OK - rebooting into serial DFU (CDC only, no drive)");
  } else if (strcmp(arg, "ota") == 0) {
    strcpy(reply, "OK - rebooting into BLE OTA DFU");
  } else if (arg[0] == 0 || strcmp(arg, "uf2") == 0) {
    strcpy(reply, "OK - rebooting into UF2 (drive appears in a few seconds)");
  } else {
    strcpy(reply, "ERR: dfu [uf2|serial|ota]");
    return true;
  }
  _dfu_at = millis() + 700;
  if (_dfu_at == 0) _dfu_at = 1;
  _dfu_mode = (strcmp(arg, "serial") == 0) ? 1 : (strcmp(arg, "ota") == 0 ? 2 : 0);
#else
  strcpy(reply, "ERR: not an nRF52 board");
#endif
  return true;
}

bool NodeMaintenance::handleCommand(uint32_t sender_timestamp, const char* command, char* reply) {
  if (dfuCommand(sender_timestamp, command, reply)) return true;
#ifdef FW_OTA
  if (_fw.handleCommand(sender_timestamp, command, reply)) return true;
#endif
  if (silenceCommand(command, reply)) return true;
  if (txStallCommand(command, reply)) return true;
  if (pwrCommand(sender_timestamp, command, reply)) return true;
  if (strcmp(command, "get boot") == 0) {
#if defined(NRF52_PLATFORM)
    if (_hardfault_seen) {
      sprintf(reply, "> RESETREAS=0x%08lX, HARDFAULT before it: PC=%08lX LR=%08lX PSR=%08lX",
              (unsigned long) _reset_reason, (unsigned long) _hardfault[0],
              (unsigned long) _hardfault[1], (unsigned long) _hardfault[2]);
    } else {
      sprintf(reply, "> RESETREAS=0x%08lX, no hardfault", (unsigned long) _reset_reason);
    }
#else
    strcpy(reply, "> not recorded on this platform");
#endif
    return true;
  }
  return false;
}

// --- battery thresholds & adaptive power saving ---------------------------------
// /pwr_guard (NODE_PWR_GUARD): bootlock & cutoff, see helpers/LowVoltageGuard.h
// /pwr_save  (all boards):     adaptive rxgain & rxps, see helpers/BatteryPowerSave.h
// Saved in their own small files, not in prefs: no prefs-layout change.

#define PWR_SAVE_FILE "/pwr_save"
// reply head when a threshold is in force but its file could not be written
#define PWR_NOT_SAVED "Error: not saved, applies only until reboot:"

#ifdef NODE_PWR_GUARD
#define PWR_GUARD_FILE "/pwr_guard"
#ifndef PWRMGT_BOOTLOCK_DEFAULT
  #ifdef PWRMGT_VOLTAGE_BOOTLOCK
    #define PWRMGT_BOOTLOCK_DEFAULT PWRMGT_VOLTAGE_BOOTLOCK
  #else
    #define PWRMGT_BOOTLOCK_DEFAULT 0
  #endif
#endif
#ifndef PWRMGT_CUTOFF_DEFAULT
  #define PWRMGT_CUTOFF_DEFAULT 0
#endif

static void fmtMv(char* out, uint16_t mv) {
  if (mv == 0) strcpy(out, "off"); else sprintf(out, "%u mV", (unsigned) mv);
}
#endif

#ifdef NODE_PWR_GUARD
// The saved thresholds, the build defaults without a usable file.
void NodeMaintenance::pwrGuardLoad(FILESYSTEM* fs, uint16_t gv[2]) {
  gv[0] = PWRMGT_BOOTLOCK_DEFAULT;
  gv[1] = PWRMGT_CUTOFF_DEFAULT;
  if (fs && fs->exists(PWR_GUARD_FILE)) {
#if defined(RP2040_PLATFORM)
    File f = fs->open(PWR_GUARD_FILE, "r");
#else
    File f = fs->open(PWR_GUARD_FILE);
#endif
    if (f) {
      uint16_t r[2];
      if (f.read((uint8_t*) r, sizeof(r)) == sizeof(r) && !LowVoltageGuard::validate(r[0], r[1])) {
        gv[0] = r[0]; gv[1] = r[1];
      }
      f.close();
    }
  }
}

void NodeMaintenance::bootlockCheck(FILESYSTEM* fs) {
  uint16_t gv[2];
  pwrGuardLoad(fs, gv);
  nrf().bootVoltageCheck(gv[0]);   // below it this does not return
}
#endif

void NodeMaintenance::pwrBegin() {
  uint32_t now = millis();
#ifdef NODE_PWR_GUARD
  uint16_t gv[2];
  pwrGuardLoad(_fs, gv);
  _pwr.begin(now, gv[0], gv[1]);
  Serial.printf("boot: pwr bootlock %u mV, cutoff %u mV (0 = off), battery %u mV\n",
                (unsigned) gv[0], (unsigned) gv[1], (unsigned) _board.getBattMilliVolts());
  // Below the bootlock this does not return: SYSTEMOFF until the LPCOMP wakes it.
  // Also latches the reset/shutdown reasons, so it runs with the bootlock off too.
  nrf().bootVoltageCheck(gv[0]);
#endif

  uint16_t sv[4] = { 0, 0, 0, 0 };
  if (_fs && _fs->exists(PWR_SAVE_FILE)) {
#if defined(RP2040_PLATFORM)
    File f = _fs->open(PWR_SAVE_FILE, "r");
#else
    File f = _fs->open(PWR_SAVE_FILE);
#endif
    if (f) {
      uint16_t r[4];
      if (f.read((uint8_t*) r, sizeof(r)) == sizeof(r)) {
        if (!BatteryPowerSave::validate(r[0], r[1])) { sv[0] = r[0]; sv[1] = r[1]; }
        if (!BatteryPowerSave::validate(r[2], r[3])) { sv[2] = r[2]; sv[3] = r[3]; }
      }
      f.close();
    }
  }
  _pwr_save.begin(now, sv[0], sv[1], sv[2], sv[3]);
  if (sv[0] || sv[2]) {
    Serial.printf("boot: pwr save rxgain %u/%u rxps %u/%u (0 = off)\n",
                  (unsigned) sv[0], (unsigned) sv[1], (unsigned) sv[2], (unsigned) sv[3]);
  }
}

#ifdef NODE_PWR_GUARD
bool NodeMaintenance::pwrGuardSave() {
  uint16_t v[2] = { _pwr.bootlock(), _pwr.cutoff() };
  return writeStateFile(_fs, PWR_GUARD_FILE, v, sizeof(v));
}
#endif

bool NodeMaintenance::pwrSaveStore() {
  uint16_t v[4] = {
    _pwr_save.rxgainLow(), _pwr_save.rxgainHigh(),
    _pwr_save.rxpsLow(), _pwr_save.rxpsHigh()
  };
  return writeStateFile(_fs, PWR_SAVE_FILE, v, sizeof(v));
}

void NodeMaintenance::pwrApplyRxGain(uint16_t batt_mv) {
  if (_pwr_save.rxgainActive()) {
    _radio.setRxBoostedGainMode(false);
    Serial.printf("pwr: battery %u mV, adaptive rxgain off\n", (unsigned) batt_mv);
  } else {
    bool restore = _prefs ? (_prefs->rx_boosted_gain != 0) : true;
    _radio.setRxBoostedGainMode(restore);
    Serial.printf("pwr: battery %u mV, adaptive rxgain restored (%s)\n",
                  (unsigned) batt_mv, restore ? "on" : "off");
  }
}

void NodeMaintenance::pwrApplyRxPs(uint16_t batt_mv) {
#ifdef WITH_RX_POWERSAVING
  if (!_prefs || _prefs->rxps.enabled) return;   // respect manual RXPS config
  if (_pwr_save.rxpsActive()) {
    RxPowerSavingConfig cfg = {};
    cfg.enabled = 1;
    cfg.level = RX_POWERSAVING_BALANCED_LEVEL;
    cfg.preamble = RX_POWERSAVING_PROFILE_PREAMBLE;
    bool ok = applyRxPowerSavingConfig(&cfg, _prefs->sf, _prefs->bw, &_radio);
    Serial.printf("pwr: battery %u mV, adaptive rxps balanced %s\n",
                  (unsigned) batt_mv, ok ? "enabled" : "failed");
  } else {
    _radio.setRxPowerSaving(false, _prefs->rxps.rx_us, _prefs->rxps.sleep_us);
    Serial.printf("pwr: battery %u mV, adaptive rxps restored (continuous)\n", (unsigned) batt_mv);
  }
#else
  (void)batt_mv;
#endif
}

void NodeMaintenance::pwrTick() {
  uint32_t now = millis();
  if (_pwr_reassert) {
    uint8_t which = _pwr_reassert;
    _pwr_reassert = 0;
    if ((which & BatteryPowerSave::CHANGED_RXGAIN) && _pwr_save.rxgainActive()) pwrApplyRxGain(_board.getBattMilliVolts());
    if ((which & BatteryPowerSave::CHANGED_RXPS) && _pwr_save.rxpsActive())     pwrApplyRxPs(_board.getBattMilliVolts());
  }
  if (!_pwr_save.due(now)) return;
  uint16_t real_mv = _board.getBattMilliVolts();
  bool real_ext = _board.isExternalPowered();
#ifdef NODE_PWR_GUARD
  if (_pwr.poll(now, real_mv, real_ext)) {
    Serial.printf("pwr: battery %u mV, below the cutoff %u mV %u times in a row, switching off\n",
                  (unsigned) real_mv, (unsigned) _pwr.cutoff(), (unsigned) LowVoltageGuard::CUTOFF_SAMPLES);
    delay(100);   // let the line out
    nrf().lowVoltageShutdown();   // does not return; the LPCOMP wakes it
  }
#endif
  uint16_t save_mv = real_mv;
  bool save_ext = real_ext;
#ifdef BENCH_BATT_OVERRIDE
  if (_bench_batt_on) {
    save_mv = _bench_batt_mv;
    save_ext = false;
  }
#endif
  uint8_t changed = _pwr_save.poll(now, save_mv, save_ext);
  if (changed & BatteryPowerSave::CHANGED_RXGAIN) pwrApplyRxGain(save_mv);
  if (changed & BatteryPowerSave::CHANGED_RXPS)   pwrApplyRxPs(save_mv);
}

bool NodeMaintenance::pwrCommand(uint32_t sender_timestamp, const char* command, char* reply) {
  // A manual radio.rxgain/rxps falls through to CommonCLI (returns false), but
  // must not undo an active battery stage: re-apply it on the next loop.
  _pwr_reassert |= pwr_args::touchesAdaptive(command);
#if defined(BENCH_VBAT_PROBE) && defined(NRF52_PLATFORM) && defined(BATTERY_PIN) && defined(ADC_MULTIPLIER)
  // Bench only: raw battery ADC with a chosen acquisition time and sample
  // count, to calibrate the reading against a reference (INA226 in the
  // battery line). Read-only, so allowed from the remote CLI too.
  //   bench vbat <tacq_us 3|5|10|15|20|40> <n 1..64> [cal]
  if (strncmp(command, "bench vbat", 10) == 0 && (command[10] == 0 || command[10] == ' ')) {
    int tacq = 3, n = 16;
    char cal[4] = {0};
    sscanf(&command[10], "%d %d %3s", &tacq, &n, cal);
    if (n < 1) n = 1;
    if (n > 64) n = 64;
#ifdef VBAT_ENABLE
    digitalWrite(VBAT_ENABLE, LOW);
#endif
    analogReadResolution(12);
    analogReference(AR_INTERNAL_3_0);
    if (cal[0] == 'c') analogCalibrateOffset();
    analogSampleTime((uint8_t) tacq);
    uint32_t sum = 0, lo = 0xFFFF, hi = 0;
    for (int k = 0; k < n; k++) {
      uint32_t v = analogRead(BATTERY_PIN);
      sum += v;
      if (v < lo) lo = v;
      if (v > hi) hi = v;
    }
    analogSampleTime(3);   // the core's default, for everyone else
    float raw = (float) sum / n;
    sprintf(reply, "> vbat tacq=%d n=%d%s raw=%.2f (%lu..%lu) mv=%.1f board=%u",
            tacq, n, cal[0] == 'c' ? " cal" : "", raw, (unsigned long) lo, (unsigned long) hi,
            raw * ADC_MULTIPLIER * AREF_VOLTAGE / 4.096f, (unsigned) _board.getBattMilliVolts());
    return true;
  }
#endif
#ifdef BENCH_BATT_OVERRIDE
  if (strncmp(command, "bench batt", 10) == 0 && (command[10] == 0 || command[10] == ' ')) {
    if (sender_timestamp != 0) {
      strcpy(reply, "ERR: bench batt is local-only");
      return true;
    }
    const char* arg = (command[10] == ' ') ? &command[11] : "";
    while (*arg == ' ') arg++;
    if (*arg == 0) {
      if (_bench_batt_on) {
        sprintf(reply, "> bench batt %u mV (real %u mV%s)",
                (unsigned) _bench_batt_mv, (unsigned) _board.getBattMilliVolts(),
                _board.isExternalPowered() ? ", USB" : "");
      } else {
        sprintf(reply, "> bench batt off (real %u mV%s)",
                (unsigned) _board.getBattMilliVolts(),
                _board.isExternalPowered() ? ", USB" : "");
      }
      return true;
    }
    if (strcmp(arg, "off") == 0) {
      _bench_batt_on = false;
      strcpy(reply, "OK - bench batt off");
      return true;
    }
    if (strcmp(arg, "poll") == 0) {
      uint16_t mv = _bench_batt_on ? _bench_batt_mv : _board.getBattMilliVolts();
      bool ext = _bench_batt_on ? false : _board.isExternalPowered();
      uint8_t changed = _pwr_save.step(mv, ext);
      if (changed & BatteryPowerSave::CHANGED_RXGAIN) pwrApplyRxGain(mv);
      if (changed & BatteryPowerSave::CHANGED_RXPS)   pwrApplyRxPs(mv);
      sprintf(reply, "OK - poll %u mV%s, rxgain=%s rxps=%s",
              (unsigned) mv, ext ? " (USB)" : "",
              _pwr_save.rxgainActive() ? "ON" : "off",
              _pwr_save.rxpsActive() ? "ON" : "off");
      return true;
    }
    uint16_t mv = 0;
    if (!pwr_args::parseU16(arg, &mv) || mv > 5000) {
      strcpy(reply, "Error: bench batt <0-5000 mV|off|poll>");
      return true;
    }
    _bench_batt_on = true;
    _bench_batt_mv = mv;
    sprintf(reply, "OK - bench batt %u mV (simulates battery, no USB)", (unsigned) mv);
    return true;
  }
#else
  (void)sender_timestamp;
#endif

  if (strcmp(command, "get pwr") == 0) {
    char save[64];
    if (_pwr_save.rxgainLow() == 0 && _pwr_save.rxpsLow() == 0) {
      strcpy(save, "off");
    } else {
      size_t pos = 0;
      save[0] = 0;
      if (_pwr_save.rxgainLow() != 0) {
        pos += (size_t) snprintf(save + pos, sizeof(save) - pos, "rxgain %u/%u(%s)",
                                 (unsigned) _pwr_save.rxgainLow(), (unsigned) _pwr_save.rxgainHigh(),
                                 _pwr_save.rxgainActive() ? "ON" : "off");
      }
      if (_pwr_save.rxpsLow() != 0) {
        snprintf(save + pos, sizeof(save) - pos, "%srxps %u/%u(%s)",
                 pos ? " " : "",
                 (unsigned) _pwr_save.rxpsLow(), (unsigned) _pwr_save.rxpsHigh(),
                 _pwr_save.rxpsActive() ? "ON" : "off");
      }
    }
    uint16_t disp_mv = _board.getBattMilliVolts();
    const char* ext_tag = _board.isExternalPowered() ? ", USB" : "";
#ifdef BENCH_BATT_OVERRIDE
    if (_bench_batt_on) {
      disp_mv = _bench_batt_mv;
      ext_tag = ", bench";
    }
#endif
#ifdef NODE_PWR_GUARD
    char a[12], b[12];
    fmtMv(a, _pwr.bootlock());
    fmtMv(b, _pwr.cutoff());
    uint8_t why = nrf().getShutdownReason();
    snprintf(reply, 150, "> bootlock %s, cutoff %s, batt %u mV (boot %u)%s, save %s, off: %s",
             a, b, (unsigned) disp_mv, (unsigned) nrf().getBootVoltage(),
             ext_tag, save, nrf().getShutdownReasonString(why));
#else
    snprintf(reply, 150, "> batt %u mV%s, save %s", (unsigned) disp_mv, ext_tag, save);
#endif
    return true;
  }

  bool is_rxgain = strncmp(command, "set pwr.rxgain ", 15) == 0;
  bool is_rxps = strncmp(command, "set pwr.rxps ", 13) == 0;
  if (is_rxgain || is_rxps) {
#ifndef WITH_RX_POWERSAVING
    if (is_rxps) {
      strcpy(reply, "Error: RXPS not compiled in");
      return true;
    }
#endif
    const char* arg = command + (is_rxgain ? 15 : 13);
    uint16_t lo = 0, hi = 0;
    if (!pwr_args::parseSavePair(arg, &lo, &hi)) {
      sprintf(reply, "Error: use <low_mv> [high_mv] or off (%u-%u mV)",
              (unsigned) BatteryPowerSave::MIN_MV, (unsigned) BatteryPowerSave::MAX_MV);
      return true;
    }
    const char* err = BatteryPowerSave::validate(lo, hi);
    if (err) {
      sprintf(reply, "Error: %s (%u-%u mV or off)", err,
              (unsigned) BatteryPowerSave::MIN_MV, (unsigned) BatteryPowerSave::MAX_MV);
      return true;
    }
    uint8_t changed = is_rxgain ? _pwr_save.setRxgain(lo, hi) : _pwr_save.setRxps(lo, hi);
    const char* head = pwrSaveStore() ? "OK -" : PWR_NOT_SAVED;
    if (changed & BatteryPowerSave::CHANGED_RXGAIN) pwrApplyRxGain(_board.getBattMilliVolts());
    if (changed & BatteryPowerSave::CHANGED_RXPS)   pwrApplyRxPs(_board.getBattMilliVolts());
    if (lo == 0) {
      sprintf(reply, "%s %s save off", head, is_rxgain ? "rxgain" : "rxps");
    } else {
      sprintf(reply, "%s %s save <%u mV, restore >=%u mV", head,
              is_rxgain ? "rxgain" : "rxps", (unsigned) lo, (unsigned) hi);
    }
    return true;
  }

#ifdef NODE_PWR_GUARD
  char a[12], b[12];
  bool is_boot = strncmp(command, "set pwr.bootlock ", 17) == 0;
  bool is_cut = strncmp(command, "set pwr.cutoff ", 15) == 0;
  if (!is_boot && !is_cut) return false;
  const char* arg = command + (is_boot ? 17 : 15);
  uint16_t mv = 0;
  // strict: atoi("abc") = 0 would switch the guard off, 69000 would wrap to 3464
  if (!pwr_args::parseGuardMv(arg, &mv)) {
    sprintf(reply, "Error: use <mV> or off (%u-%u mV)",
            (unsigned) LowVoltageGuard::MIN_MV, (unsigned) LowVoltageGuard::MAX_MV);
    return true;
  }
  uint16_t boot = is_boot ? mv : _pwr.bootlock();
  uint16_t cut = is_cut ? mv : _pwr.cutoff();
  const char* err = LowVoltageGuard::validate(boot, cut);
  if (err) {
    sprintf(reply, "Error: %s (%u-%u mV or off)", err,
            (unsigned) LowVoltageGuard::MIN_MV, (unsigned) LowVoltageGuard::MAX_MV);
    return true;
  }
  // No threshold above the battery right now: a mast admin would lock the node
  // out -- it would not start after a reboot, or switch off within minutes.
  uint16_t batt = _board.getBattMilliVolts();
  if (mv != 0 && !_board.isExternalPowered() && batt >= LowVoltageGuard::GLITCH_MV && mv >= batt) {
    sprintf(reply, "Error: battery is %u mV now, a threshold of %u mV would lock the node out",
            (unsigned) batt, (unsigned) mv);
    return true;
  }
  _pwr.set(boot, cut);
  const char* head = pwrGuardSave() ? "OK -" : PWR_NOT_SAVED;
  fmtMv(a, _pwr.bootlock());
  fmtMv(b, _pwr.cutoff());
  sprintf(reply, "%s bootlock %s, cutoff %s", head, a, b);
  return true;
#else
  return false;
#endif
}
