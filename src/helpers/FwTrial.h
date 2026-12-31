#pragma once

// CUSTOM (TeTeHacko): the application's side of the firmware rollback on nRF52840
// (-D FW_ROLLBACK=1 on top of FW_OTA). The contract with the bootloader is in
// FwRollback.h, what an admin sees in docs/nrf52-rollback.md.
#if defined(NRF52_PLATFORM) && defined(FW_ROLLBACK)

#include <Arduino.h>

namespace FwTrial {
// This start is the trial of a new image: 60 s of a running loop with the receiver on
// confirm it, any reset before that brings the previous image back.
bool pending();
void tick(bool rx);
// Watchdog channel 7, once this is not (or no longer) a trial. Channel 0 stays with
// NRF52Board::feedWatchdogTimer().
void feed();

// NULL: `fw apply` can keep the running image. Otherwise why not -- then it works as
// it does without this feature.
const char *unavailable();

// One step per call: 0 = go on, 1 = the backup is there and hashes to `sha`, -1 = failed
// (unavailable() says so from now on). `size` bytes from APP_START.
int backup(uint32_t size, const uint8_t sha[32]);
void backupStop();
int backupPercent(uint32_t size); // -1: none running

// What became of the last update: true if it was taken back.
bool rolledBack(const uint8_t *new_sha = NULL); // of this very image, if given
bool backupWasBad();                             // due, but the running image had to stay
const char *rolledBackVersion();
const char *rolledBackReason();
}

#endif
