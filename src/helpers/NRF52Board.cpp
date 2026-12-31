#if defined(NRF52_PLATFORM)
#include "NRF52Board.h"
#ifdef FW_ROLLBACK
#include "FwTrial.h"
#endif

#if !defined(NO_RETAINED_CLOCK)
// CUSTOM (TeTeHacko): the wall-clock record VolatileRTCClock carries across a warm
// reset (ArduinoHelpers.h). .noinit: the startup code neither copies nor zeroes it.
extern "C" {
  uint32_t g_retained_clock[3] __attribute__((section(".noinit")));
  uint8_t g_retained_clock_status = 0;
  // `clkreboot` (CommonCLI.cpp, weak) -- otherwise the record would put the
  // clock it is throwing away straight back after the reboot.
  void retainedClockInvalidate() { g_retained_clock[0] = 0; }
}
#endif

// CUSTOM (TeTeHacko): hardfault recorder. On a fault, save the stacked PC/LR/PSR
// to g_hardfault_record and reset; simple_repeater/main.cpp prints it on the next
// boot. Both halves had to move here (18. 10. 2026):
//  - The record lived at a fixed 0x2003FFF0, the top of RAM, which is where the
//    Adafruit bootloader's stack lands on the reset after the fault. .noinit
//    (after .bss) survives, same as the retained clock.
//  - The handler was a patch in the framework's utility/debug.cpp and it NEVER
//    linked: the core is built as an archive, the startup's weak
//    HardFault_Handler already satisfies the vector table, so the linker never
//    pulled debug.o in (nm on any build showed only the weak symbol). An object
//    of the application is always linked, so a strong definition here wins.
//    debug.o would only come in with CFG_DEBUG (dbgPrintVersion() in the core's
//    main.cpp), which would then be a duplicate symbol -- no env sets it.
#define HARDFAULT_MAGIC 0xFA010DEB
extern "C" {
  uint32_t g_hardfault_record[4] __attribute__((section(".noinit")));   // magic, pc, lr, psr

  void HardFault_c_handler(uint32_t* sp) {
    g_hardfault_record[1] = sp[6];   // stacked PC
    g_hardfault_record[2] = sp[5];   // stacked LR
    g_hardfault_record[3] = sp[7];   // stacked xPSR
    g_hardfault_record[0] = HARDFAULT_MAGIC;
    NVIC_SystemReset();
  }

  __attribute__((naked)) void HardFault_Handler(void) {
    __asm volatile(
      "tst lr, #4            \n"
      "ite eq                \n"
      "mrseq r0, msp         \n"
      "mrsne r0, psp         \n"
      "b HardFault_c_handler \n");
  }
}
#include <target.h>

#include <bluefruit.h>
#include <nrf_soc.h>
#include <nrf_wdt.h>

#ifdef USE_CC310_HW_CRYPTO
#include <Adafruit_nRFCrypto.h>
#endif

// Power Management global variables
static uint32_t reset_reason = 0;     // Reset/Startup reason
static uint8_t shutdown_reason = 0;   // Shutdown reason

// Early constructor - runs before SystemInit() clears the registers
// Priority 101 ensures this runs before SystemInit (102) and before
// any C++ static constructors (default 65535)
static void __attribute__((constructor(101))) nrf52_early_reset_capture() {
  reset_reason = NRF_POWER->RESETREAS;
  shutdown_reason = NRF_POWER->GPREGRET2;
}

uint32_t NRF52Board::getResetReason() const {
  return reset_reason;
}

uint8_t NRF52Board::getShutdownReason() const {
  return shutdown_reason;
}

static BLEDfu bledfu;

static void connect_callback(uint16_t conn_handle) {
  (void)conn_handle;
  MESH_DEBUG_PRINTLN("BLE client connected");
}

static void disconnect_callback(uint16_t conn_handle, uint8_t reason) {
  (void)conn_handle;
  (void)reason;

  MESH_DEBUG_PRINTLN("BLE client disconnected");
}

void NRF52Board::begin() {
  startup_reason = BD_STARTUP_NORMAL;

  // init watchdog timer
  #if defined(WATCHDOG_TIMER_SECONDS) && WATCHDOG_TIMER_SECONDS > 0
  initWatchdogTimer(WATCHDOG_TIMER_SECONDS);
  #endif

  #ifdef USE_CC310_HW_CRYPTO
    // CC310 TRNG is higher quality and environment-independent vs radio RSSI noise.
    nRFCrypto.begin();
  #endif
}

void NRF52Board::loop() {
  #ifdef WATCHDOG_TIMER_SECONDS
  feedWatchdogTimer();
  #endif
}

void NRF52Board::initWatchdogTimer(uint32_t timeout_seconds) {
  
  // convert seconds to 32.768 kHz ticks
  uint32_t ticks = (uint32_t)timeout_seconds * 32768UL;

  // init watchdog
  nrf_wdt_behaviour_set(NRF_WDT, NRF_WDT_BEHAVIOUR_RUN_SLEEP); // keep counting while CPU idles, else a blocked loop task never trips it
  nrf_wdt_reload_value_set(NRF_WDT, ticks);
  nrf_wdt_reload_request_enable(NRF_WDT, NRF_WDT_RR0);

  // start watchdog
  nrf_wdt_task_trigger(NRF_WDT, NRF_WDT_TASK_START);

  // initial feed
  feedWatchdogTimer();

}

void NRF52Board::feedWatchdogTimer() {
  nrf_wdt_reload_request_set(NRF_WDT, NRF_WDT_RR0);
#ifdef FW_ROLLBACK
  FwTrial::feed();
#endif
}

#ifdef NRF52_POWER_MANAGEMENT
#include "nrf.h"

void NRF52Board::pwrmgtInit() {
  if (pwrmgt_initialised) return;
  boot_voltage_mv = 0;  // Will be set by checkBootVoltage()

  // Clear registers for next boot
  // Note: At this point SoftDevice may or may not be enabled
  uint8_t sd_enabled = 0;
  sd_softdevice_is_enabled(&sd_enabled);
  if (sd_enabled) {
    sd_power_reset_reason_clr(0xFFFFFFFF);
    sd_power_gpregret_clr(1, 0xFF);
  } else {
    NRF_POWER->RESETREAS = 0xFFFFFFFF;  // Write 1s to clear
    NRF_POWER->GPREGRET2 = 0;
  }

  // Log reset/shutdown info
  if (shutdown_reason != SHUTDOWN_REASON_NONE) {
    MESH_DEBUG_PRINTLN("PWRMGT: Reset = %s (0x%lX); Shutdown = %s (0x%02X)",
      getResetReasonString(reset_reason), (unsigned long)reset_reason,
      getShutdownReasonString(shutdown_reason), shutdown_reason);
  } else {
    MESH_DEBUG_PRINTLN("PWRMGT: Reset = %s (0x%lX)",
      getResetReasonString(reset_reason), (unsigned long)reset_reason);
  }
  pwrmgt_initialised = true;
}

const char* NRF52Board::getResetReasonString(uint32_t reason) {
  if (reason & POWER_RESETREAS_RESETPIN_Msk) return "Reset Pin";
  if (reason & POWER_RESETREAS_DOG_Msk) return "Watchdog";
  if (reason & POWER_RESETREAS_SREQ_Msk) return "Soft Reset";
  if (reason & POWER_RESETREAS_LOCKUP_Msk) return "CPU Lockup";
  #ifdef POWER_RESETREAS_LPCOMP_Msk
    if (reason & POWER_RESETREAS_LPCOMP_Msk) return "Wake from LPCOMP";
  #endif
  #ifdef POWER_RESETREAS_VBUS_Msk
    if (reason & POWER_RESETREAS_VBUS_Msk) return "Wake from VBUS";
  #endif
  #ifdef POWER_RESETREAS_OFF_Msk
    if (reason & POWER_RESETREAS_OFF_Msk) return "Wake from GPIO";
  #endif
  #ifdef POWER_RESETREAS_DIF_Msk
    if (reason & POWER_RESETREAS_DIF_Msk) return "Debug Interface";
  #endif
  return "Cold Boot";
}

const char* NRF52Board::getShutdownReasonString(uint8_t reason) {
  switch (reason) {
    case SHUTDOWN_REASON_NONE:         return "None";
    case SHUTDOWN_REASON_LOW_VOLTAGE:  return "Low Voltage";
    case SHUTDOWN_REASON_USER:         return "User Request";
    case SHUTDOWN_REASON_BOOT_PROTECT: return "Boot Protection";
  }
  return "Unknown";
}

bool NRF52Board::checkBootVoltage(const PowerMgtConfig* config) {
  pwrmgtInit();

  // Read boot voltage
  boot_voltage_mv = getBattMilliVolts();
  
  if (config->voltage_bootlock == 0) return true;  // Protection disabled

  // Skip check if externally powered
  if (isExternalPowered()) {
    MESH_DEBUG_PRINTLN("PWRMGT: Boot check skipped (external power)");
    boot_voltage_mv = getBattMilliVolts();
    return true;
  }

  MESH_DEBUG_PRINTLN("PWRMGT: Boot voltage = %u mV (threshold = %u mV)",
      boot_voltage_mv, config->voltage_bootlock);

  // Only trigger shutdown if reading is valid (>1000mV) AND below threshold
  // This prevents spurious shutdowns on ADC glitches or uninitialized reads
  if (boot_voltage_mv > 1000 && boot_voltage_mv < config->voltage_bootlock) {
    MESH_DEBUG_PRINTLN("PWRMGT: Boot voltage too low - entering protective shutdown");

    initiateShutdown(SHUTDOWN_REASON_BOOT_PROTECT);
    return false;  // Should never reach this
  }

  return true;
}

void NRF52Board::initiateShutdown(uint8_t reason) {
  enterSystemOff(reason);
}

void NRF52Board::enterSystemOff(uint8_t reason) {
  MESH_DEBUG_PRINTLN("PWRMGT: Entering SYSTEMOFF (%s)", getShutdownReasonString(reason));

  // CUSTOM (TeTeHacko): every shutdown ends here (poweroff, pwr.cutoff, bootlock),
  // and SYSTEMOFF does not touch the radio or the GPS: they kept drawing current.
  shutdownPeripherals();

  // Record shutdown reason in GPREGRET2
  uint8_t sd_enabled = 0;
  sd_softdevice_is_enabled(&sd_enabled);
  if (sd_enabled) {
    sd_power_gpregret_clr(1, 0xFF);
    sd_power_gpregret_set(1, reason);
  } else {
    NRF_POWER->GPREGRET2 = reason;
  }

  // Flush serial buffers
  Serial.flush();
  delay(100);

  // Enter SYSTEMOFF
  if (sd_enabled) {
    uint32_t err = sd_power_system_off();
    if (err == NRF_ERROR_SOFTDEVICE_NOT_ENABLED) {  //SoftDevice not enabled
      sd_enabled = 0;
    }
  }

  if (!sd_enabled) {
    // SoftDevice not available; write directly to POWER->SYSTEMOFF
    NRF_POWER->SYSTEMOFF = POWER_SYSTEMOFF_SYSTEMOFF_Enter;
  }

  // If we get here, something went wrong. Reset to recover.
  NVIC_SystemReset();
}

void NRF52Board::configureVoltageWake(uint8_t ain_channel, uint8_t lpcomp_refsel) {
  pwrmgtWakeArmVbus();
  if (!isPwrMgtInitialised()) {
    MESH_DEBUG_PRINTLN("PWRMGT: LPCOMP wake not armed. Reason: Power Management not initialised");
    return;
  }
  if (!getWakeLpcompSupported()) {
    MESH_DEBUG_PRINTLN("PWRMGT: LPCOMP wake not armed. Reason: LPCOMP unsupported on variant");
    return;
  }
  // LPCOMP is not managed by SoftDevice - direct register access required
  // Halt and disable before reconfiguration
  NRF_LPCOMP->TASKS_STOP = 1;
  NRF_LPCOMP->ENABLE = LPCOMP_ENABLE_ENABLE_Disabled;

  // Select analog input (AIN0-7 maps to PSEL 0-7)
  NRF_LPCOMP->PSEL = ((uint32_t)PWRMGT_LPCOMP_AIN << LPCOMP_PSEL_PSEL_Pos) & LPCOMP_PSEL_PSEL_Msk;

  // Reference: REFSEL (0-6=1/8..7/8, 7=ARef, 8-15=1/16..15/16)
  NRF_LPCOMP->REFSEL = ((uint32_t)lpcomp_refsel << LPCOMP_REFSEL_REFSEL_Pos) & LPCOMP_REFSEL_REFSEL_Msk;

  // Detect UP events (voltage rises above threshold for battery recovery)
  NRF_LPCOMP->ANADETECT = LPCOMP_ANADETECT_ANADETECT_Up;

  // Clear stale events/interrupts before enabling wake
  NRF_LPCOMP->EVENTS_READY = 0;
  NRF_LPCOMP->EVENTS_DOWN = 0;
  NRF_LPCOMP->EVENTS_UP = 0;
  NRF_LPCOMP->EVENTS_CROSS = 0;

  NRF_LPCOMP->INTENCLR = 0xFFFFFFFF;
  NRF_LPCOMP->INTENSET = LPCOMP_INTENSET_UP_Msk;

  // Enable LPCOMP
  NRF_LPCOMP->ENABLE = LPCOMP_ENABLE_ENABLE_Enabled;
  NRF_LPCOMP->TASKS_START = 1;

  // Wait for comparator to settle
  for (uint8_t i = 0; i < 20 && !NRF_LPCOMP->EVENTS_READY; i++) {
    delayMicroseconds(50);
  }

  if (lpcomp_refsel == 7) {
    MESH_DEBUG_PRINTLN("PWRMGT: LPCOMP wake armed (AIN%d, ref=ARef)", PWRMGT_LPCOMP_AIN);
  } else if (lpcomp_refsel <= 6) {
    MESH_DEBUG_PRINTLN("PWRMGT: LPCOMP wake armed (AIN%d, ref=%d/8 VDD)", PWRMGT_LPCOMP_AIN, lpcomp_refsel + 1);
  } else {
    uint8_t ref_num = (uint8_t)((lpcomp_refsel - 8) * 2 + 1);
    MESH_DEBUG_PRINTLN("PWRMGT: LPCOMP wake armed (AIN%d, ref=%d/16 VDD)", PWRMGT_LPCOMP_AIN, ref_num);
  }
}

void NRF52Board::pwrmgtWakeArmVbus() {
  uint8_t sd_enabled = 0;
  sd_softdevice_is_enabled(&sd_enabled);
  if (sd_enabled) {
    sd_power_usbdetected_enable(1);
  } else {
    NRF_POWER->EVENTS_USBDETECTED = 0;
    NRF_POWER->INTENSET = POWER_INTENSET_USBDETECTED_Msk;
  }
  MESH_DEBUG_PRINTLN("PWRMGT: VBUS wake armed");
}
#endif

static void enableNrf52Dcdc() {
  uint8_t sd_enabled = 0;
  sd_softdevice_is_enabled(&sd_enabled);
  if (sd_enabled) {
    sd_power_dcdc_mode_set(NRF_POWER_DCDC_ENABLE);
  } else {
    NRF_POWER->DCDCEN = 1;
  }
}

void NRF52BoardDCDC::begin() {
  NRF52Board::begin();

  // Enable DC/DC converter for improved power efficiency
  enableNrf52Dcdc();
}

void NRF52BoardDCDC::onBootComplete() {
  NRF52Board::onBootComplete();

  // SoftDevice (Bluefruit.begin()) starts after board.begin(). On XIAO x4
  // (11/2026) DCDCEN read 1 after boot with or without this call, so it is a
  // safeguard in case a SoftDevice/board combination resets NRF_POWER to LDO.
  enableNrf52Dcdc();
}

bool NRF52Board::isExternalPowered() {
  // Check if SoftDevice is enabled before using its API
  uint8_t sd_enabled = 0;
  sd_softdevice_is_enabled(&sd_enabled);

  if (sd_enabled) {
    uint32_t usb_status;
    sd_power_usbregstatus_get(&usb_status);
    return (usb_status & POWER_USBREGSTATUS_VBUSDETECT_Msk) != 0;
  } else {
    return (NRF_POWER->USBREGSTATUS & POWER_USBREGSTATUS_VBUSDETECT_Msk) != 0;
  }
}

#ifdef PWR_DUTY_INSTRUMENT
// CUSTOM (TeTeHacko): bench instrument (opt-in, -D PWR_DUTY_INSTRUMENT). Measures
// what share of wall time the MCU is awake: the loop calls sleep() every pass, so
// the gap between a sleep() return and the next sleep() entry is CPU-awake time,
// and the WFE span inside is asleep. Combined with `recv` from stats-packets it
// gives the CPU cost per received packet (the part a radio-side filter could cut).
// Prints one line to Serial every ~10 s. No effect unless the flag is set.
static uint64_t s_awake_us = 0, s_asleep_us = 0;
static uint32_t s_last_exit_us = 0, s_wakes = 0, s_report_us = 0;
static bool s_have_exit = false;
// Pure per-packet CPU time, measured in Dispatcher::processRecvPacket (immune to
// BLE/USB background wakes, unlike the awake/asleep duty above).
extern uint64_t g_pkt_proc_us;
extern uint32_t g_pkt_proc_count;
#endif

// CUSTOM (TeTeHacko): tickless idle for the loop (tth #20). sd_app_evt_wait()
// inside loop_task never lets FreeRTOS reach its idle task, so the 1024 Hz
// RTC1 tick wakes the CPU ~1000x a second (measured: a 100 Hz tick alone saves
// 0.34 mA on XIAO at 3.3 V). Blocking the loop task on a task notification
// instead hands the CPU to the idle task, whose vPortSuppressTicksAndSleep()
// (configUSE_TICKLESS_IDLE=1, clears FPU/CRYPTOCELL pending itself) sleeps
// until the next real deadline. The DIO1 ISR (RadioLibWrappers setFlag) gives
// the notification, so a received packet is handled at once; everything else
// that only polls (USB/BLE console, timers) waits at most the timeout.
// Queued TX never waits: hasPendingWork() keeps the loop from sleeping at all.
// 0 = old behaviour (sd_app_evt_wait in the loop task).
#ifndef NRF52_TICKLESS_MAX_MS
  #define NRF52_TICKLESS_MAX_MS 50
#endif
static TaskHandle_t volatile s_sleep_task = NULL;   // read from nrf52WakeFromISR()

extern "C" void nrf52WakeFromISR(void) {
  TaskHandle_t t = s_sleep_task;
  if (t == NULL) return;
  BaseType_t woken = pdFALSE;
  vTaskNotifyGiveFromISR(t, &woken);
  portYIELD_FROM_ISR(woken);
}

void NRF52Board::sleep(uint32_t secs) {
  // Clear FPU interrupt flags to avoid insomnia
  // see errata 87 for details https://docs.nordicsemi.com/bundle/errata_nRF52840_Rev3/page/ERR/nRF52840/Rev3/latest/anomaly_840_87.html
  #if (__FPU_USED == 1)
  __set_FPSCR(__get_FPSCR() & ~(0x0000009F)); 
  (void) __get_FPSCR();
  NVIC_ClearPendingIRQ(FPU_IRQn);
  #endif

  // Clear pending CRYPTOCELL interrupt to avoid WFE/sd_app_evt_wait() insomnia.
  // Adafruit_nRFCrypto polls CC310 with CRYPTOCELL_IRQn disabled in NVIC, so
  // completed crypto/TRNG calls leave it pending (same workaround as Adafruit
  // core wiring.c / port_cmsis_systick.c).
  #ifdef NRF_CRYPTOCELL
  NVIC_ClearPendingIRQ(CRYPTOCELL_IRQn);
  #endif

  // On nRF52, we use event-driven sleep instead of timed sleep
  // The 'secs' parameter is ignored - we wake on any interrupt
  uint8_t sd_enabled = 0;
  sd_softdevice_is_enabled(&sd_enabled);

#ifdef PWR_DUTY_INSTRUMENT
  uint32_t t_enter = micros();
  if (s_have_exit) s_awake_us += (uint32_t)(t_enter - s_last_exit_us);
#endif

  if (sd_enabled && NRF52_TICKLESS_MAX_MS > 0 && xTaskGetSchedulerState() == taskSCHEDULER_RUNNING) {
    // A notification given before this point (ISR raced the loop) is counted,
    // so the take returns at once instead of sleeping on a ready packet.
    s_sleep_task = xTaskGetCurrentTaskHandle();
    ulTaskNotifyTake(pdTRUE, pdMS_TO_TICKS(NRF52_TICKLESS_MAX_MS));
  } else if (sd_enabled) {
    // first call processes pending softdevice events, second call sleeps.
    sd_app_evt_wait();
    sd_app_evt_wait();
  } else {
    // softdevice is disabled, use raw WFE
    __SEV();
    __WFE();
    __WFE();
  }

#ifdef PWR_DUTY_INSTRUMENT
  uint32_t t_exit = micros();
  s_asleep_us += (uint32_t)(t_exit - t_enter);
  s_last_exit_us = t_exit;
  s_have_exit = true;
  s_wakes++;
  if ((uint32_t)(t_exit - s_report_us) >= 10000000UL) {
    s_report_us = t_exit;
    uint64_t tot = s_awake_us + s_asleep_us;
    uint32_t permille = tot ? (uint32_t)((s_awake_us * 1000) / tot) : 0;
    Serial.printf("PWRDUTY awake_ms=%lu asleep_ms=%lu wakes=%lu duty_permille=%lu pkt_us=%lu pkt_n=%lu\r\n",
                  (unsigned long)(s_awake_us / 1000), (unsigned long)(s_asleep_us / 1000),
                  (unsigned long)s_wakes, (unsigned long)permille,
                  (unsigned long)(g_pkt_proc_us), (unsigned long)g_pkt_proc_count);
  }
#endif
}

// Temperature from NRF52 MCU
float NRF52Board::getMCUTemperature() {
  uint8_t sd_enabled = 0;
  sd_softdevice_is_enabled(&sd_enabled);
  if (sd_enabled) {
    uint32_t err_code;
    int32_t temp;
    err_code = sd_temp_get(&temp);
    if (err_code == NRF_SUCCESS) {
      return (float)temp * 0.25f;
    } else {
      return NAN;
    }
  } else {
    NRF_TEMP->TASKS_START = 1; // Start temperature measurement

    long startTime = millis();
    while (NRF_TEMP->EVENTS_DATARDY == 0) { // Wait for completion. Should complete in 50us
      if(millis() - startTime > 5) {  // To wait 5ms just in case
        NRF_TEMP->TASKS_STOP = 1;
        return NAN;
      }
    }
  }

  NRF_TEMP->EVENTS_DATARDY = 0; // Clear event flag

  int32_t temp = NRF_TEMP->TEMP; // In 0.25 *C units
  NRF_TEMP->TASKS_STOP = 1;

  return temp * 0.25f; // Convert to *C
}

void NRF52Board::shutdownPeripherals() {
  // Power off the display if any
#ifdef DISPLAY_CLASS
  if (display.isOn()) {
    display.turnOff();
  }
#endif
  // Prep LoRa radio for power down
  #ifdef P_LORA_RESET
    digitalWrite(P_LORA_RESET, HIGH);  // preload OUT latch so pinMode can't glitch NRESET low
    pinMode(P_LORA_RESET, OUTPUT);
    digitalWrite(P_LORA_RESET, LOW);   // deliberate hardware reset (datasheet: >=100us)
    delayMicroseconds(200);
    digitalWrite(P_LORA_RESET, HIGH);
  #endif
  #if defined(P_LORA_SCLK) && defined(P_LORA_MISO) && defined(P_LORA_MOSI)
    SPI.setPins(P_LORA_MISO, P_LORA_SCLK, P_LORA_MOSI);
    SPI.begin(); // SPI may not be started on some shutdown paths, need it to shut down radio
  #endif
  #ifdef P_LORA_BUSY
    pinMode(P_LORA_BUSY, INPUT);
    uint32_t started_at = millis();
    while (digitalRead(P_LORA_BUSY) && millis() - started_at < 10) {} //wait for radio to be ready
  #endif
  #ifdef P_LORA_NSS
    pinMode(P_LORA_NSS, OUTPUT);
    digitalWrite(P_LORA_NSS, HIGH);
  #endif
  // Power off LoRa
  radio_driver.powerOff();
  // CUSTOM (TeTeHacko): before radio_init() (boot below the bootlock voltage)
  // RadioLib does not know the SX126x command format yet and its sleep() sends
  // no opcode. BUSY stays low then, so send SetSleep (cold start) by hand.
  #if defined(P_LORA_BUSY) && defined(P_LORA_NSS) && (defined(USE_SX1262) || defined(USE_SX1268))
    if (digitalRead(P_LORA_BUSY) == LOW) {
      SPI.beginTransaction(SPISettings(2000000, MSBFIRST, SPI_MODE0));
      digitalWrite(P_LORA_NSS, LOW);
      SPI.transfer(0x84);
      SPI.transfer(0x00);
      digitalWrite(P_LORA_NSS, HIGH);
      SPI.endTransaction();
    }
  #endif

  // Keep LoRa inactive during deepsleep
  #ifdef P_LORA_NSS
    digitalWrite(P_LORA_NSS, HIGH);
  #endif

  // Power off GPS if any
  if(sensors.getLocationProvider() != NULL) {
    sensors.getLocationProvider()->stop();
  }

#ifdef USE_CC310_HW_CRYPTO
    nRFCrypto.end();
#endif

  // Flush serial buffers
  Serial.flush();
  delay(100);
}

void NRF52Board::powerOff() {
  shutdownPeripherals();

  // Enter SYSTEMOFF
  uint8_t sd_enabled = 0;
  sd_softdevice_is_enabled(&sd_enabled);
  if (sd_enabled) { // SoftDevice is enabled
    sd_power_system_off();
  } else { // SoftDevice is not enable
    NRF_POWER->SYSTEMOFF = POWER_SYSTEMOFF_SYSTEMOFF_Enter;
  }
}

bool NRF52Board::getBootloaderVersion(char* out, size_t max_len) {
    static const char BOOTLOADER_MARKER[] = "UF2 Bootloader ";
    const uint8_t* flash = (const uint8_t*)0x000FB000; // earliest known info.txt location is 0xFB90B, latest is 0xFCC4B

    for (uint32_t i = 0; i < 0x3000 - (sizeof(BOOTLOADER_MARKER) - 1); i++) {
        if (memcmp(&flash[i], BOOTLOADER_MARKER, sizeof(BOOTLOADER_MARKER) - 1) == 0) {
            const char* ver = (const char*)&flash[i + sizeof(BOOTLOADER_MARKER) - 1];
            size_t len = 0;
            while (len < max_len - 1 && ver[len] != '\0' && ver[len] != ' ' && ver[len] != '\n' && ver[len] != '\r') {
                out[len] = ver[len];
                len++;
            }
            out[len] = '\0';
            return len > 0; // bootloader string is non-empty
        }
    }
    return false;
}

static SoftwareTimer gdfu_reset_timer;
static void gdfu_reset_cb(TimerHandle_t) { enterOTADfu(); }

bool NRF52Board::startOTAUpdate(const char *id, char reply[]) {
#ifdef FW_ROLLBACK
  if (FwTrial::pending()) {
    strcpy(reply, "ERR: trial boot, wait for confirmation");
    return true; // false would turn the reply into "Error"
  }
#endif
  // GDFU bootloader (https://github.com/jbrazio/gdfu-bootloader) receives firmware over an
  // SX1262 GFSK radio link from a GDFU proxy (https://github.com/jbrazio/gdfu-proxy) instead
  // of BLE. Its image ships a single OTA transport, so there is no BLE DFU to hand off to:
  // the BLE DFU service below would never complete. Reboot straight into the bootloader,
  // which then beacons over GFSK and waits for the proxy.
  char bl_ver[32];
  if (getBootloaderVersion(bl_ver, sizeof(bl_ver)) && strncmp(bl_ver, "gdfu-", 5) == 0) {
    // Defer reset so the CLI reply can still go out.
    gdfu_reset_timer.begin(2000, gdfu_reset_cb, NULL, false);
    gdfu_reset_timer.start();
    // Reply with the target_id the GDFU bootloader beacons (low 32 bits of the BLE MAC), so the
    // user can pick this node out of the targets the GDFU client discovers.
    sprintf(reply, "OK: 0x%08lx", (unsigned long)NRF_FICR->DEVICEADDR[0]);
    return true;
  }

  // Config the peripheral connection with maximum bandwidth
  // more SRAM required by SoftDevice
  // Note: All config***() function must be called before begin()
  Bluefruit.configPrphBandwidth(BANDWIDTH_MAX);
  Bluefruit.configPrphConn(92, BLE_GAP_EVENT_LENGTH_MIN, 16, 16);

  if (!Bluefruit.begin(1, 0)) return false;

  // Set max power. Accepted values are: -40, -30, -20, -16, -12, -8, -4, 0, 4
  Bluefruit.setTxPower(4);
  // Set the BLE device name
  Bluefruit.setName(ota_name);

  Bluefruit.Periph.setConnectCallback(connect_callback);
  Bluefruit.Periph.setDisconnectCallback(disconnect_callback);

  // To be consistent OTA DFU should be added first if it exists
  bledfu.begin();

  // Set up and start advertising
  // Advertising packet
  Bluefruit.Advertising.addFlags(BLE_GAP_ADV_FLAGS_LE_ONLY_GENERAL_DISC_MODE);
  Bluefruit.Advertising.addTxPower();
  Bluefruit.Advertising.addName();

  /* Start Advertising
    - Enable auto advertising if disconnected
    - Interval:  fast mode = 20 ms, slow mode = 152.5 ms
    - Timeout for fast mode is 30 seconds
    - Start(timeout) with timeout = 0 will advertise forever (until connected)

    For recommended advertising interval
    https://developer.apple.com/library/content/qa/qa1931/_index.html
  */
  Bluefruit.Advertising.restartOnDisconnect(true);
  Bluefruit.Advertising.setInterval(32, 244); // in unit of 0.625 ms
  Bluefruit.Advertising.setFastTimeout(30);   // number of seconds in fast mode
  Bluefruit.Advertising.start(0);             // 0 = Don't stop advertising after n seconds

  uint8_t mac_addr[6];
  memset(mac_addr, 0, sizeof(mac_addr));
  Bluefruit.getAddr(mac_addr);
  sprintf(reply, "OK - mac: %02X:%02X:%02X:%02X:%02X:%02X", mac_addr[5], mac_addr[4], mac_addr[3],
          mac_addr[2], mac_addr[1], mac_addr[0]);

  return true;
}
#endif
