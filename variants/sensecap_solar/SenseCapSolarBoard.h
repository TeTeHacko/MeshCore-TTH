#pragma once

#include <MeshCore.h>
#include <Arduino.h>
#include <helpers/NRF52Board.h>

// CUSTOM (TeTeHacko): a solar node in an enclosure blinks for no one -- no white
// heartbeat, no blue (pin 12) on every LoRa TX. The upstream flags stay and -U
// cannot override them (SCons puts -U after CPPDEFINES), so one define takes
// both back here. The pins are still driven LOW in begin().
#ifdef SENSECAP_SOLAR_NO_LEDS
#undef SENSECAP_SOLAR_WHITE_LED
#undef P_LORA_TX_LED
#endif

class SenseCapSolarBoard : public NRF52BoardDCDC {
#ifdef SENSECAP_SOLAR_WHITE_LED
  // Dimmed white-LED heartbeat state (repeater builds only; enabled with
  // -D SENSECAP_SOLAR_WHITE_LED in the PlatformIO env, so room-server and
  // companion firmwares sharing this board class are unaffected).
  bool white_led_ota_active_ = false;
  bool white_led_pulse_active_ = false;
  uint32_t white_led_last_pulse_at_ = 0;

  void whiteLedHeartbeatOn();    // start 1 kHz PWM at 10% duty on LED_WHITE
  void whiteLedHeartbeatOff();   // stop/release PWM, hold LED_WHITE LOW
  void updateWhiteStatusLed();   // non-blocking 100 ms pulse every 5000 ms
#endif

protected:
#ifdef NRF52_POWER_MANAGEMENT
  void initiateShutdown(uint8_t reason) override;
#endif

public:
  SenseCapSolarBoard() : NRF52Board("SENSECAP_SOLAR_OTA") {}
  void begin();

  // CUSTOM (TeTeHacko): `set adc.multiplier` (0 = the nominal divider ratio ADC_MULTIPLIER)
  float adc_mult_ = 0.0f;
  float adcMultiplier() const { return adc_mult_ > 0.0f ? adc_mult_ : ADC_MULTIPLIER; }
  bool setAdcMultiplier(float multiplier) override { adc_mult_ = multiplier; return true; }
  float getAdcMultiplier() const override { return adcMultiplier(); }

#ifdef SENSECAP_SOLAR_WHITE_LED
  // Runs the white-LED heartbeat; invoked by the example main loops via the
  // existing board.loop() call (must chain to NRF52BoardDCDC::loop() to feed the watchdog).
  void loop() override;
  bool startOTAUpdate(const char *id, char reply[]) override;
#endif

#if defined(P_LORA_TX_LED)
  void onBeforeTransmit() override {
    digitalWrite(P_LORA_TX_LED, HIGH);   // turn TX LED on
  }
  void onAfterTransmit() override {
    digitalWrite(P_LORA_TX_LED, LOW);   // turn TX LED off
  }
#endif

  uint16_t getBattMilliVolts() override {
    digitalWrite(VBAT_ENABLE, LOW);
    int adcvalue = 0;
    analogReadResolution(12);
    analogReference(AR_INTERNAL_3_0);
#ifndef SENSECAP_VBAT_RAW_READ
    // CUSTOM (TeTeHacko): the divider has no capacitor at the ADC pin and is
    // ~340 kOhm there, while the core's 3 us acquisition is rated for 10 kOhm
    // (40 us for 800 kOhm), so a single read came out ~76 mV low; the
    // uncalibrated SAADC offset cost another ~30 mV. Hence 40 us acquisition,
    // offset calibration (again every 10 min: it drifts with temperature) and
    // 16 samples. On one unit (SenseCAP 10857195, 11. 12. 2026) that read
    // 3839-3840 mV against 3860 mV on an INA226 in the battery line at a
    // multiplier of 3.0; the nominal ratio (~2.961) reads ~1 % below that.
    // `set adc.multiplier` optionally calibrates a given unit to a meter.
    // No settle delay: the divider stays on (VBAT_ENABLE LOW since begin()),
    // the switched-off divider (reverted, 2fe3ac3a) was what needed one.
    static unsigned long cal_at = 0;
    if (cal_at == 0 || millis() - cal_at > 600000UL) {
      analogCalibrateOffset();
      cal_at = millis() | 1;
    }
    analogSampleTime(40);
    uint32_t sum = 0;
    for (int i = 0; i < 16; i++) sum += analogRead(BATTERY_PIN);
    analogSampleTime(3);   // the core's default, for every other analogRead()
    return (uint16_t) (sum * adcMultiplier() * AREF_VOLTAGE / (4.096f * 16));
#endif
    adcvalue = analogRead(BATTERY_PIN);
    return (adcvalue * ADC_MULTIPLIER * AREF_VOLTAGE) / 4.096;
  }

  const char* getManufacturerName() const override {
    return "Seeed SenseCap Solar";
  }

  void powerOff() override {
#ifdef SENSECAP_SOLAR_WHITE_LED
    whiteLedHeartbeatOff();   // stop/release the heartbeat PWM before shutdown
#endif
    digitalWrite(LED_WHITE, LOW);
    digitalWrite(LED_BLUE, LOW);

#ifdef PIN_USER_BTN
    while (digitalRead(PIN_USER_BTN) == LOW);
    // Keep pull-up enabled in system-off so the wake line doesn't float low.
    nrf_gpio_cfg_sense_input(digitalPinToInterrupt(g_ADigitalPinMap[PIN_USER_BTN]), NRF_GPIO_PIN_PULLUP, NRF_GPIO_PIN_SENSE_LOW);
#elif defined(PIN_BUTTON1)
    while (digitalRead(PIN_BUTTON1) == LOW);
    // Keep pull-up enabled in system-off so the wake line doesn't float low.
    nrf_gpio_cfg_sense_input(digitalPinToInterrupt(g_ADigitalPinMap[PIN_BUTTON1]), NRF_GPIO_PIN_PULLUP, NRF_GPIO_PIN_SENSE_LOW);
#endif

#ifdef NRF52_POWER_MANAGEMENT
    initiateShutdown(SHUTDOWN_REASON_USER);
#else
    NRF52Board::powerOff();
#endif
  }
};
