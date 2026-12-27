#include "EnvironmentSensorManager.h"

#include <Wire.h>

#if ENV_PIN_SDA && ENV_PIN_SCL
#define TELEM_WIRE &Wire1  // Use Wire1 as the I2C bus for Environment Sensors
#else
#define TELEM_WIRE &Wire  // Use default I2C bus for Environment Sensors
#endif

#ifdef NRF52_PLATFORM
static bool telem_wire_stopped = false;
#endif

// ============================================================
// Sensor library includes and static driver instances
// ============================================================

#if ENV_INCLUDE_BME680_BSEC
#ifndef TELEM_BME680_ADDRESS
#define TELEM_BME680_ADDRESS 0x76
#endif
#define TELEM_BME680_SEALEVELPRESSURE_HPA (1013.25)
#include <bsec.h>
#include <Adafruit_LittleFS.h>
#include <InternalFileSystem.h>
static const uint8_t bsec_config_iaq[] = {
#include "config/generic_33v_3s_28d/bsec_iaq.txt" // 3.3v, LP, 28 day background calibration window
};
static Bsec     bsec_iaq;
static float    bsec_temperature     = 0;
static float    bsec_humidity        = 0;
static float    bsec_pressure_hpa    = 0;
static float    bsec_iaq_val         = 0;
static uint8_t  bsec_accuracy        = 0;
static bool     bsec_active          = false;
static bool     bsec_data_ready      = false;
static bool     bsec_first_save_done = false;
static uint32_t bsec_last_save_ms    = 0;
#define BSEC_STATE_FILE "/bsec_state.bin"
#define BSEC_SAVE_INTERVAL_MS (8UL * 60 * 60 * 1000) // 8 hour state-save interval
#endif

#ifdef ENV_INCLUDE_BME680
#ifndef TELEM_BME680_ADDRESS
#define TELEM_BME680_ADDRESS 0x76
#endif
#define TELEM_BME680_SEALEVELPRESSURE_HPA (1013.25)
#include <Adafruit_BME680.h>
static Adafruit_BME680 BME680(TELEM_WIRE);
#endif

#ifdef ENV_INCLUDE_BMP085
#define TELEM_BMP085_SEALEVELPRESSURE_HPA (1013.25)
#include <Adafruit_BMP085.h>
static Adafruit_BMP085 BMP085;
#endif

#if ENV_INCLUDE_AHTX0
#ifndef TELEM_AHTX_ADDRESS
#define TELEM_AHTX_ADDRESS      0x38      // AHT10, AHT20 temperature and humidity sensor I2C address
#endif
#include <Adafruit_AHTX0.h>
static Adafruit_AHTX0 AHTX0;
#endif

#if ENV_INCLUDE_BME280
#ifndef TELEM_BME280_ADDRESS
#define TELEM_BME280_ADDRESS    0x76      // BME280 environmental sensor I2C address
#endif
#define TELEM_BME280_SEALEVELPRESSURE_HPA (1013.25)    // Atmospheric pressure at sea level
#include <Adafruit_BME280.h>
static Adafruit_BME280 BME280;
#endif

#if ENV_INCLUDE_BMP280
#ifndef TELEM_BMP280_ADDRESS
#define TELEM_BMP280_ADDRESS    0x76      // BMP280 environmental sensor I2C address
#endif
#define TELEM_BMP280_SEALEVELPRESSURE_HPA (1013.25)    // Atmospheric pressure at sea level
#include <Adafruit_BMP280.h>
static Adafruit_BMP280 BMP280(TELEM_WIRE);
#endif

#if ENV_INCLUDE_BMP3XX
#ifndef TELEM_BMP3XX_ADDRESS
#define TELEM_BMP3XX_ADDRESS    0x77      // BMP388/BMP390, SDO high (0x76 with SDO to GND)
#endif
#define TELEM_BMP3XX_SEALEVELPRESSURE_HPA (1013.25)
#include <Adafruit_BMP3XX.h>
static Adafruit_BMP3XX BMP3XX;
#endif

#if ENV_INCLUDE_SHTC3
#include <Adafruit_SHTC3.h>
static Adafruit_SHTC3 SHTC3;
#endif

#if ENV_INCLUDE_SHT4X
#ifndef TELEM_SHT4X_ADDRESS
#define TELEM_SHT4X_ADDRESS 0x44
#endif
#include <SensirionI2cSht4x.h>
static SensirionI2cSht4x SHT4X;
#endif

#if ENV_INCLUDE_LPS22HB
#include <Arduino_LPS22HB.h>
LPS22HBClass LPS22HB(*TELEM_WIRE);
#endif

#if ENV_INCLUDE_INA3221
#ifndef TELEM_INA3221_ADDRESS
#define TELEM_INA3221_ADDRESS     0x42    // INA3221 3 channel current sensor I2C address
#endif
#ifndef TELEM_INA3221_SHUNT_VALUE
#define TELEM_INA3221_SHUNT_VALUE 0.100 // most variants will have a 0.1 ohm shunts
#endif
#ifndef TELEM_INA3221_NUM_CHANNELS
#define TELEM_INA3221_NUM_CHANNELS 3
#endif
#include <Adafruit_INA3221.h>
static Adafruit_INA3221 INA3221;
#endif

#if ENV_INCLUDE_INA219
#ifndef TELEM_INA219_ADDRESS
#define TELEM_INA219_ADDRESS    0x40      // INA219 single channel current sensor I2C address
#endif
#ifndef TELEM_INA219_SHUNT_VALUE
#define TELEM_INA219_SHUNT_VALUE 0.100    // CUSTOM (TeTeHacko): what Adafruit's calibration assumes
#endif
#include <Adafruit_INA219.h>
static Adafruit_INA219 INA219(TELEM_INA219_ADDRESS);
#endif

#if ENV_INCLUDE_INA260
#ifndef TELEM_INA260_ADDRESS
#define TELEM_INA260_ADDRESS    0x41      // INA260 single channel current sensor I2C address
#endif
#include <Adafruit_INA260.h>
static Adafruit_INA260 INA260;
#endif

#if ENV_INCLUDE_INA226
#ifndef TELEM_INA226_ADDRESS
#define TELEM_INA226_ADDRESS     0x44
#endif
// CUSTOM (TeTeHacko): overridable -- LaskaKit's INA226 modules carry a 10 mOhm
// shunt (marked R010), not 0.1 Ohm; with the wrong value current reads 10x low.
#ifndef TELEM_INA226_SHUNT_VALUE
#define TELEM_INA226_SHUNT_VALUE 0.100
#endif
#ifndef TELEM_INA226_MAX_AMP
#define TELEM_INA226_MAX_AMP     0.8
#endif
#include <INA226.h>
static INA226 INA226(TELEM_INA226_ADDRESS, TELEM_WIRE);
// CUSTOM (TeTeHacko): INA226 modules ship at 0x40 as often as at 0x44.
#define TELEM_INA226_ALT_ADDR(addr) ((uint8_t)((addr) == 0x40 ? 0x44 : 0x40))
static class INA226 INA226_ALT(TELEM_INA226_ALT_ADDR(TELEM_INA226_ADDRESS), TELEM_WIRE);
static class INA226* active_ina226 = &INA226;   // `class`: the object INA226 hides the type
#endif

#if ENV_INCLUDE_INA219 || ENV_INCLUDE_INA226 || ENV_INCLUDE_INA3221
// CUSTOM (TeTeHacko): the shunt is a property of the module, not of the
// firmware -- `sensor set ina.shunt <mOhm>`, kept in prefs (ina_shunt), 0 = the
// build's value for the chip. INA219/INA226 current is computed here from the
// shunt voltage (as in the Chytra Budka), so a new value needs no recalibration;
// INA3221 gets it through its driver.
static float ina_shunt_mohm = 0;
static float ina_shunt_ohm(float build_default) {
  return ina_shunt_mohm > 0 ? ina_shunt_mohm / 1000.0f : build_default;
}
#endif

#if ENV_INCLUDE_INA226
// CUSTOM (TeTeHacko): `sensor set ina.coulomb 1` -- the INA226 in the battery
// line as a charge counter (CoulombCounter.h). Off by default: then the chip
// sleeps between telemetry reads as before. On, it converts continuously
// (~0.33 mA of its own, the only cost: the MCU reads it once per result,
// ~8.6 s, inside a loop that wakes every <= 50 ms anyway).
#include "CoulombCounter.h"
static bool ina_coulomb_on = false;
static uint32_t ina_coulomb_last_ms = 0;
static CoulombCounter ina_cc;
static int32_t ina_coulomb_bus_mv = 0;
#define INA_COULOMB_PERIOD_MS 8600   // (8.244 ms shunt + 0.14 ms bus) x 1024 averages
#endif

#if ENV_INCLUDE_INA228
#ifndef TELEM_INA228_ADDRESS
#define TELEM_INA228_ADDRESS    0x45      // INA228 single channel current sensor I2C address
#endif
#ifndef TELEM_INA228_SHUNT_VALUE
#define TELEM_INA228_SHUNT_VALUE  0.015   // shunt resistor in ohm
#endif
#ifndef TELEM_INA228_MAX_AMP
#define TELEM_INA228_MAX_AMP      10.0    // expected max current in A
#endif
#include <INA228.h>
static INA228 INA228(TELEM_INA228_ADDRESS, TELEM_WIRE);
#endif

#if ENV_INCLUDE_MLX90614
#ifndef TELEM_MLX90614_ADDRESS
#define TELEM_MLX90614_ADDRESS 0x5A      // MLX90614 IR temperature sensor I2C address
#endif
#include <Adafruit_MLX90614.h>
static Adafruit_MLX90614 MLX90614;
#endif

#if ENV_INCLUDE_VL53L0X
#ifndef TELEM_VL53L0X_ADDRESS
#define TELEM_VL53L0X_ADDRESS 0x29      // VL53L0X time-of-flight distance sensor I2C address
#endif
#include <Adafruit_VL53L0X.h>
static Adafruit_VL53L0X VL53L0X;
#endif

#if ENV_INCLUDE_RAK12035
#ifndef TELEM_RAK12035_ADDRESS
#define TELEM_RAK12035_ADDRESS 0x20      // RAK12035 Soil Moisture sensor I2C address
#endif
#include "RAK12035_SoilMoisture.h"
static RAK12035_SoilMoisture RAK12035;
#endif

// ============================================================
// I2C bus scanner
// Probes every valid address and records which ones ACK.
// This runs before any sensor library is touched, so a missing
// or misbehaving device cannot stall or crash the boot sequence.
// ============================================================

static void scanI2CBus(TwoWire* wire, bool found[128]) {
  for (uint8_t addr = 0x08; addr < 0x78; addr++) {
    wire->beginTransmission(addr);
    found[addr] = (wire->endTransmission() == 0);
  }
}

#ifdef ENV_INCLUDE_VEML7700
#include "Adafruit_VEML7700.h"
static Adafruit_VEML7700 VEML7700;
#endif

// ============================================================
// Per-sensor init and query functions
//
// init(wire, address) — called only when the address was seen
//   on the bus. Returns 0 on failure, or the number of
//   telemetry channels the sensor will consume (1 for all
//   single-output sensors; INA3221 returns one per enabled
//   hardware channel; MLX90614 and RAK12035+calibration
//   return 2).
//
// query(channel, sub_channel, lpp) — called once per active
//   sensor entry during querySensors(). sub_channel is always
//   0 for single-output sensors.
// ============================================================

// Sensors sleep between reads -- CUSTOM (TeTeHacko). Telemetry is read only when
// someone asks, but several drivers leave their chip converting continuously
// after begin(): INA219 ~0.7 mA, INA226/INA260/INA3221 ~0.3-0.35 mA, BMP280 in
// normal mode. Each one is put to sleep after init and runs one triggered (or
// forced) conversion per query; power-down keeps the configuration. On a 0.5 W
// solar node in December a single INA219 was 15-20 % of the budget. The ones
// not touched already sleep on their own (BME280 forced, BME680 performReading,
// SHT4x, AHTX0, LPS22HB one-shot, BMP085; SHTC3 only after its first read, so
// it is sent to sleep right after init). Idea and first patch (INA219):
// Alkel Brostl.

#if ENV_INCLUDE_AHTX0
static uint8_t init_ahtx0(TwoWire* wire, uint8_t addr) {
  return AHTX0.begin(wire, 0, addr) ? 1 : 0;
}
static void query_ahtx0(uint8_t ch, uint8_t, CayenneLPP& lpp) {
  sensors_event_t humidity, temp;
  AHTX0.getEvent(&humidity, &temp);
  lpp.addTemperature(ch, temp.temperature);
  lpp.addRelativeHumidity(ch, humidity.relative_humidity);
}
#endif

#ifdef ENV_INCLUDE_BME680
static uint8_t init_bme680(TwoWire*, uint8_t addr) {
  // Wire was set in the static constructor; begin() takes address only.
  return BME680.begin(addr) ? 1 : 0;
}
static void query_bme680(uint8_t ch, uint8_t, CayenneLPP& lpp) {
  if (BME680.performReading()) {
    lpp.addTemperature(ch, BME680.temperature);
    lpp.addRelativeHumidity(ch, BME680.humidity);
    const float pressure_hpa = BME680.pressure / 100.0f;
    lpp.addBarometricPressure(ch, pressure_hpa);
    lpp.addAltitude(ch, 44330.0f * (1.0f - powf(pressure_hpa / (float)TELEM_BME680_SEALEVELPRESSURE_HPA, 0.1903f)));
    lpp.addGenericSensor(ch, BME680.gas_resistance);
  }
}
#endif

#if ENV_INCLUDE_BME280
static uint8_t init_bme280(TwoWire* wire, uint8_t addr) {
  if (!BME280.begin(addr, wire)) return 0;
  BME280.setSampling(Adafruit_BME280::MODE_FORCED,
                     Adafruit_BME280::SAMPLING_X1,
                     Adafruit_BME280::SAMPLING_X1,
                     Adafruit_BME280::SAMPLING_X1,
                     Adafruit_BME280::FILTER_OFF,
                     Adafruit_BME280::STANDBY_MS_1000);
  return 1;
}
static void query_bme280(uint8_t ch, uint8_t, CayenneLPP& lpp) {
  if (BME280.takeForcedMeasurement()) {
    lpp.addTemperature(ch, BME280.readTemperature());
    lpp.addRelativeHumidity(ch, BME280.readHumidity());
    lpp.addBarometricPressure(ch, BME280.readPressure() / 100);
    lpp.addAltitude(ch, BME280.readAltitude(TELEM_BME280_SEALEVELPRESSURE_HPA));
  }
}
#endif

#if ENV_INCLUDE_BMP280
static uint8_t init_bmp280(TwoWire*, uint8_t addr) {
  // BMP280 static instance was constructed with TELEM_WIRE; begin() uses it.
  if (!BMP280.begin(addr)) return 0;
  // CUSTOM (TeTeHacko): forced mode, see "Sensors sleep between reads" above.
  // begin() leaves it in normal mode with 1 ms standby, i.e. measuring all the
  // time; same oversampling as begin()'s defaults, so the readings do not change.
  BMP280.setSampling(Adafruit_BMP280::MODE_FORCED,
                     Adafruit_BMP280::SAMPLING_X16,
                     Adafruit_BMP280::SAMPLING_X16,
                     Adafruit_BMP280::FILTER_OFF,
                     Adafruit_BMP280::STANDBY_MS_1);
  return 1;
}
static void query_bmp280(uint8_t ch, uint8_t, CayenneLPP& lpp) {
  if (!BMP280.takeForcedMeasurement()) return;
  lpp.addTemperature(ch, BMP280.readTemperature());
  lpp.addBarometricPressure(ch, BMP280.readPressure() / 100);
  lpp.addAltitude(ch, BMP280.readAltitude(TELEM_BMP280_SEALEVELPRESSURE_HPA));
}
#endif

#if ENV_INCLUDE_BMP3XX
// CUSTOM (TeTeHacko): BMP388/BMP390. begin_I2C() checks the chip ID (0x50 /
// 0x60) and leaves the chip asleep; performReading() runs one forced
// conversion and the chip goes back to sleep on its own, so it costs nothing
// between telemetry reads (see "Sensors sleep between reads" above).
static uint8_t init_bmp3xx(TwoWire* wire, uint8_t addr) {
  if (!BMP3XX.begin_I2C(addr, wire)) return 0;
  BMP3XX.setTemperatureOversampling(BMP3_OVERSAMPLING_2X);
  BMP3XX.setPressureOversampling(BMP3_OVERSAMPLING_8X);
  BMP3XX.setIIRFilterCoeff(BMP3_IIR_FILTER_DISABLE);
  // The first conversion after init is garbage (x4, 3. 12. 2026: 806 hPa,
  // then 1011 hPa from the second read on): spend it here, not on a query.
  BMP3XX.performReading();
  return 1;
}
static void query_bmp3xx(uint8_t ch, uint8_t, CayenneLPP& lpp) {
  if (!BMP3XX.performReading()) return;
  lpp.addTemperature(ch, BMP3XX.temperature);
  lpp.addBarometricPressure(ch, BMP3XX.pressure / 100.0f);
  lpp.addAltitude(ch, 44330.0f * (1.0f - powf(BMP3XX.pressure / 100.0f / (float)TELEM_BMP3XX_SEALEVELPRESSURE_HPA, 0.1903f)));
}
#endif

#if ENV_INCLUDE_SHTC3
static uint8_t init_shtc3(TwoWire* wire, uint8_t) {
  // Adafruit_SHTC3::begin() does not accept an address (fixed at 0x70).
  if (!SHTC3.begin(wire)) return 0;
  // CUSTOM (TeTeHacko): begin() wakes it and leaves it idle (~45 uA) until the
  // first read, after which getEvent() puts it back to sleep (~0.3 uA) on its own.
  SHTC3.sleep(true);
  return 1;
}
static void query_shtc3(uint8_t ch, uint8_t, CayenneLPP& lpp) {
  sensors_event_t humidity, temp;
  SHTC3.getEvent(&humidity, &temp);
  lpp.addTemperature(ch, temp.temperature);
  lpp.addRelativeHumidity(ch, humidity.relative_humidity);
}
#endif

#if ENV_INCLUDE_SHT4X
static uint8_t init_sht4x(TwoWire* wire, uint8_t addr) {
  // SensirionI2cSht4x::begin() does not probe the hardware; use serialNumber()
  // as the actual presence check since it performs a real I2C transaction.
  SHT4X.begin(*wire, addr);
  uint32_t serial = 0;
  return (SHT4X.serialNumber(serial) == 0) ? 1 : 0;
}
static void query_sht4x(uint8_t ch, uint8_t, CayenneLPP& lpp) {
  float temperature, humidity;
  if (SHT4X.measureLowestPrecision(temperature, humidity) == 0) {
    lpp.addTemperature(ch, temperature);
    lpp.addRelativeHumidity(ch, humidity);
  }
}
#endif

#if ENV_INCLUDE_LPS22HB
static uint8_t init_lps22hb(TwoWire*, uint8_t) {
  // LPS22HBClass is constructed with the wire reference; begin() uses it.
  return LPS22HB.begin() ? 1 : 0;
}
static void query_lps22hb(uint8_t ch, uint8_t, CayenneLPP& lpp) {
  lpp.addTemperature(ch, LPS22HB.readTemperature());
  lpp.addBarometricPressure(ch, LPS22HB.readPressure() * 10); // convert kPa to hPa
}
#endif

#if ENV_INCLUDE_INA3221
static uint8_t init_ina3221(TwoWire* wire, uint8_t addr) {
  if (!INA3221.begin(addr, wire)) return 0;
  for (int i = 0; i < TELEM_INA3221_NUM_CHANNELS; i++) {
    INA3221.setShuntResistance(i, ina_shunt_ohm(TELEM_INA3221_SHUNT_VALUE));
  }
  // Each enabled hardware channel becomes its own telemetry channel.
  uint8_t enabled = 0;
  for (int i = 0; i < TELEM_INA3221_NUM_CHANNELS; i++) {
    if (INA3221.isChannelEnabled(i)) enabled++;
  }
  INA3221.setMode(INA3221_MODE_POWER_DOWN);   // sleeps between reads, see above
  return enabled > 0 ? enabled : 1;
}
static void query_ina3221(uint8_t ch, uint8_t sub_ch, CayenneLPP& lpp) {
  // One triggered pass over every enabled channel (bus + shunt, 1 ms each at
  // begin()'s settings), once per channel asked for -- a few ms each, and the
  // chip is back in power-down in between.
  INA3221.getFlags();   // reading the mask/enable register clears a stale ready flag
  INA3221.setMode(INA3221_MODE_SHUNT_BUS_TRIG);
  uint32_t start = millis();
  while (!(INA3221.getFlags() & INA3221_CONV_READY)) {
    if (millis() - start > 30) { INA3221.setMode(INA3221_MODE_POWER_DOWN); return; }
    delay(1);
  }
  // sub_ch is the index of the nth enabled hardware channel.
  uint8_t seen = 0;
  for (int i = 0; i < TELEM_INA3221_NUM_CHANNELS; i++) {
    if (INA3221.isChannelEnabled(i)) {
      if (seen == sub_ch) {
        float v = INA3221.getBusVoltage(i);
        float c = INA3221.getCurrentAmps(i);
        lpp.addVoltage(ch, v);
        lpp.addCurrent(ch, c);
        lpp.addPower(ch, v * c);
        break;
      }
      seen++;
    }
  }
  INA3221.setMode(INA3221_MODE_POWER_DOWN);
}
#endif

#if ENV_INCLUDE_INA219 || ENV_INCLUDE_INA226
// CUSTOM (TeTeHacko): TI's INA226/INA260/INA3221 answer 0x5449 ("TI") in register
// 0xFE; the INA219 has no such register. Neither Adafruit's INA219::begin() nor
// robtillaart's INA226::begin() checks the chip, so whichever table entry came
// first claimed any device on its address: an INA226 module at 0x40 was read as
// an INA219 (5.05 V bus reported as 2.02 V, current 0 -- bench x4, 12. 11. 2026),
// and the INA226 driver would happily configure an SHT4x at 0x44.
static uint16_t ti_read16(TwoWire* wire, uint8_t addr, uint8_t reg) {
  wire->beginTransmission(addr);
  wire->write(reg);
  if (wire->endTransmission() != 0) return 0xFFFF;
  if (wire->requestFrom(addr, (uint8_t)2) != 2) return 0xFFFF;
  uint16_t hi = wire->read();
  return (hi << 8) | wire->read();
}
#define TI_MANUFACTURER_ID 0x5449
#endif

#if ENV_INCLUDE_INA219
static Adafruit_INA219 INA219_ALT((TELEM_INA219_ADDRESS == 0x40) ? 0x41 : 0x40);
static Adafruit_INA219* active_ina219 = &INA219;

// INA219 has no ID register, so Adafruit_INA219::begin() accepts any device
// that ACKs. INA226, INA260 and INA3221 share its addresses and answer 0x5449
// ("TI") at register 0xFE; reject those before begin() writes INA219 config.
static bool is_ti_id_device(TwoWire* wire, uint8_t addr) {
  wire->beginTransmission(addr);
  wire->write(0xFE);
  if (wire->endTransmission() != 0) return false;
  if (wire->requestFrom(addr, (uint8_t)2) != 2) return false;
  // Separate statements: operand order of | is unspecified, the MSB comes first.
  uint8_t hi = wire->read();
  uint8_t lo = wire->read();
  return (((uint16_t)hi << 8) | lo) == 0x5449;
}

static uint8_t init_ina219(TwoWire* wire, uint8_t addr) {
  if (is_ti_id_device(wire, addr)) return 0;   // an INA226/260/3221, not ours
  active_ina219 = (addr == TELEM_INA219_ADDRESS) ? &INA219 : &INA219_ALT;
  if (!active_ina219->begin(wire)) return 0;
  active_ina219->powerSave(true);   // sleeps between reads, see above
  return active_ina219->success() ? 1 : 0;
}
static void query_ina219(uint8_t ch, uint8_t, CayenneLPP& lpp) {
  active_ina219->powerSave(false);
  if (!active_ina219->success()) return;   // bus gone: report nothing rather than stale zeros
  // begin() selects 12-bit single-sample bus and shunt conversions, 532 us each:
  // 3 ms covers the wake-up and one fresh pair with margin.
  delay(3);
  const float volts = active_ina219->getBusVoltage_V();
  const float amps = active_ina219->getShuntVoltage_mV() / 1000.0f / ina_shunt_ohm(TELEM_INA219_SHUNT_VALUE);
  lpp.addVoltage(ch, volts);
  lpp.addCurrent(ch, amps);
  lpp.addPower(ch, volts * amps);
  active_ina219->powerSave(true);
}
#endif

#if ENV_INCLUDE_INA260
static uint8_t init_ina260(TwoWire* wire, uint8_t addr) {
  if (!INA260.begin(addr, wire)) return 0;
  INA260.setMode(INA260_MODE_SHUTDOWN);   // sleeps between reads, see above
  return 1;
}
static void query_ina260(uint8_t ch, uint8_t, CayenneLPP& lpp) {
  INA260.setMode(INA260_MODE_TRIGGERED);  // one conversion, 2 x 1.1 ms at the defaults
  uint32_t start = millis();
  while (!INA260.conversionReady()) {
    if (millis() - start > 20) { INA260.setMode(INA260_MODE_SHUTDOWN); return; }
    delay(1);
  }
  lpp.addVoltage(ch, INA260.readBusVoltage() / 1000.0f);
  lpp.addCurrent(ch, INA260.readCurrent() / 1000.0f);
  lpp.addPower(ch, INA260.readPower() / 1000.0f);
  INA260.setMode(INA260_MODE_SHUTDOWN);
}
#endif

#if ENV_INCLUDE_INA226
static uint8_t init_ina226(TwoWire*, uint8_t addr) {
  // Both static instances were constructed with their address and wire.
  active_ina226 = (addr == TELEM_INA226_ADDRESS) ? &INA226 : &INA226_ALT;
  class INA226* ina = active_ina226;
  if (!ina->begin()) return 0;
  // Die ID register: device 0x226 in bits 15-4, silicon revision in 3-0 (x4's
  // module reads 0x2261), so compare the device part only.
  if (ina->getManufacturerID() != TI_MANUFACTURER_ID || (ina->getDieID() >> 4) != 0x226) return 0;
  // The chip keeps its configuration across an MCU reset, and begin() does not
  // touch it: whatever a previous firmware wrote stays (an INA219 driver's
  // config meant 128 averages, ~670 ms per conversion). Start from the defaults.
  if (!ina->reset()) return 0;
  ina->setMaxCurrentShunt(TELEM_INA226_MAX_AMP, TELEM_INA226_SHUNT_VALUE);
  return ina->shutDown() ? 1 : 0;   // sleeps between reads, see above
}
// Continuous, gapless averaging for the charge counter; false = chip gone.
static bool ina226_coulomb_start() {
  class INA226* ina = active_ina226;
  if (!ina->setAverage(INA226_1024_SAMPLES) || !ina->setShuntVoltageConversionTime(INA226_8300_us) ||
      !ina->setBusVoltageConversionTime(INA226_140_us) || !ina->setModeShuntBusContinuous()) {
    return false;
  }
  ina_coulomb_last_ms = millis();
  return true;
}
// Back to the telemetry setup: defaults (1 average, 1.1 ms), asleep.
static void ina226_coulomb_stop() {
  class INA226* ina = active_ina226;
  ina->setAverage(INA226_1_SAMPLE);
  ina->setShuntVoltageConversionTime(INA226_1100_us);
  ina->setBusVoltageConversionTime(INA226_1100_us);
  ina->shutDown();
}
// The latest averaged result into the counter, over the time since the last one.
static void ina226_coulomb_tick() {
  uint32_t now = millis();
  if ((uint32_t)(now - ina_coulomb_last_ms) < INA_COULOMB_PERIOD_MS) return;
  class INA226* ina = active_ina226;
  const float amps = ina->getShuntVoltage() / ina_shunt_ohm(TELEM_INA226_SHUNT_VALUE);
  ina_coulomb_bus_mv = (int32_t)(ina->getBusVoltage() * 1000.0f);
  ina_cc.add((int32_t)(amps * 1e6f), now - ina_coulomb_last_ms);
  ina_coulomb_last_ms = now;
}
static void query_ina226(uint8_t ch, uint8_t, CayenneLPP& lpp) {
  class INA226* ina = active_ina226;
  if (ina_coulomb_on) {   // converting continuously: the latest ~8.6 s average, chip left running
    const float amps = ina_cc.last_ua / 1e6f;
    const float volts = ina_coulomb_bus_mv / 1000.0f;
    lpp.addVoltage(ch, volts);
    lpp.addCurrent(ch, amps);
    lpp.addPower(ch, volts * amps);
    return;
  }
  // one shunt+bus conversion: 2 x 1.1 ms at the defaults
  if (!ina->setModeShuntBusTrigger() || !ina->waitConversionReady(20)) {
    ina->shutDown();
    return;
  }
  const float volts = ina->getBusVoltage();
  const float amps = ina->getShuntVoltage() / ina_shunt_ohm(TELEM_INA226_SHUNT_VALUE);
  lpp.addVoltage(ch, volts);
  lpp.addCurrent(ch, amps);
  lpp.addPower(ch, volts * amps);
  ina->shutDown();
}
#endif

#if ENV_INCLUDE_INA228
static uint8_t init_ina228(TwoWire* wire, uint8_t addr) {
  // INA228 static instance was constructed with the address; begin() uses it.
  if (!INA228.begin()) return 0;
  if (INA228.getManufacturer() != 0x5449 || INA228.getDieID() != 0x228) return 0;
  INA228.setMaxCurrentShunt(TELEM_INA228_MAX_AMP, TELEM_INA228_SHUNT_VALUE);
  return 1;
}
static void query_ina228(uint8_t ch, uint8_t, CayenneLPP& lpp) {
  lpp.addVoltage(ch, INA228.getBusVoltage());
  lpp.addCurrent(ch, INA228.getAmpere());
  lpp.addPower(ch, INA228.getWatt());
  lpp.addEnergy(ch, INA228.getKiloWattHour());
}
#endif

#if ENV_INCLUDE_MLX90614
static uint8_t init_mlx90614(TwoWire* wire, uint8_t addr) {
  return MLX90614.begin(addr, wire) ? 2 : 0;  // 2 channels: object temp, ambient temp
}
static void query_mlx90614(uint8_t ch, uint8_t sub_ch, CayenneLPP& lpp) {
  if (sub_ch == 0)
    lpp.addTemperature(ch, MLX90614.readObjectTempC());
  else
    lpp.addTemperature(ch, MLX90614.readAmbientTempC());
}
#endif

#if ENV_INCLUDE_VL53L0X
static uint8_t init_vl53l0x(TwoWire* wire, uint8_t addr) {
  return VL53L0X.begin(addr, false, wire) ? 1 : 0;
}
static void query_vl53l0x(uint8_t ch, uint8_t, CayenneLPP& lpp) {
  VL53L0X_RangingMeasurementData_t measure;
  VL53L0X.rangingTest(&measure, false);
  lpp.addDistance(ch, measure.RangeStatus != 4 ? measure.RangeMilliMeter / 1000.0f : 0.0f);
}
#endif

#ifdef ENV_INCLUDE_BMP085
static uint8_t init_bmp085(TwoWire* wire, uint8_t) {
  return BMP085.begin(0, wire) ? 1 : 0;  // mode 0 = ULTRALOWPOWER
}
static void query_bmp085(uint8_t ch, uint8_t, CayenneLPP& lpp) {
  lpp.addTemperature(ch, BMP085.readTemperature());
  lpp.addBarometricPressure(ch, BMP085.readPressure() / 100);
  lpp.addAltitude(ch, BMP085.readAltitude(TELEM_BMP085_SEALEVELPRESSURE_HPA * 100));
}
#endif

#if ENV_INCLUDE_RAK12035
static uint8_t init_rak12035(TwoWire* wire, uint8_t addr) {
  // RAK12035 requires setup() before begin().
  RAK12035.setup(*wire);
  if (!RAK12035.begin(addr)) return 0;
#ifdef ENABLE_RAK12035_CALIBRATION
  return 2;  // moisture channel + calibration channel
#else
  return 1;
#endif
}
static void query_rak12035(uint8_t ch, uint8_t sub_ch, CayenneLPP& lpp) {
  if (sub_ch == 0) {
    lpp.addTemperature(ch, RAK12035.get_sensor_temperature());
    lpp.addPercentage(ch, RAK12035.get_sensor_moisture());
  } else {
#ifdef ENABLE_RAK12035_CALIBRATION
    float cap = RAK12035.get_sensor_capacitance();
    float wet = RAK12035.get_humidity_full();
    float dry = RAK12035.get_humidity_zero();
    lpp.addFrequency(ch, cap);
    lpp.addTemperature(ch, wet);
    lpp.addPower(ch, dry);
    if (cap > dry) RAK12035.set_humidity_zero(cap);
    if (cap < wet) RAK12035.set_humidity_full(cap);
#endif
  }
}
#endif

#ifdef ENV_INCLUDE_VEML7700
static uint8_t init_veml7700(TwoWire* wire, uint8_t) {
  return VEML7700.begin(wire) ? 1 : 0;
}
static void query_veml7700(uint8_t ch, uint8_t, CayenneLPP& lpp) {
  const float lux_reading = VEML7700.readLux(VEML_LUX_AUTO);
  uint16_t lux_reading_uint;

  if(lux_reading > UINT16_MAX) lux_reading_uint = UINT16_MAX;
  else if (lux_reading < 0) lux_reading_uint = 0;
  else lux_reading_uint = (uint16_t) lux_reading;

  lpp.addLuminosity(ch, lux_reading_uint);
}
#endif

#if ENV_INCLUDE_BME680_BSEC
static void bsec_load_state() {
  using namespace Adafruit_LittleFS_Namespace;
  File f = InternalFS.open(BSEC_STATE_FILE, FILE_O_READ);
  if (!f) return;
  uint8_t state[BSEC_MAX_STATE_BLOB_SIZE];
  f.read(state, BSEC_MAX_STATE_BLOB_SIZE);
  f.close();
  bsec_iaq.setState(state);
}

static void bsec_save_state() {
  using namespace Adafruit_LittleFS_Namespace;
  uint8_t state[BSEC_MAX_STATE_BLOB_SIZE];
  bsec_iaq.getState(state);
  InternalFS.remove(BSEC_STATE_FILE);
  File f = InternalFS.open(BSEC_STATE_FILE, FILE_O_WRITE);
  if (!f) return;
  f.write(state, BSEC_MAX_STATE_BLOB_SIZE);
  f.close();
}

static uint8_t init_bme680_bsec(TwoWire* wire, uint8_t addr) {
  bsec_iaq.begin(addr, *wire);
  // bsec_init() is a pure software init and reports BSEC_OK even when nothing
  // answers on the bus. Only bme68xStatus tells us a BME68x replied, so without
  // this check BSEC claims any Bosch sensor sharing 0x76/0x77 (BME280, BMP280)
  // and that sensor never reaches its own driver. Issue #3634.
  if (bsec_iaq.bme68xStatus != BME68X_OK) return 0;
  if (bsec_iaq.bsecStatus != BSEC_OK) return 0;

  bsec_iaq.setConfig(bsec_config_iaq);
  if (bsec_iaq.bsecStatus != BSEC_OK) return 0;

  bsec_virtual_sensor_t outputs[] = {
    BSEC_OUTPUT_IAQ,
    BSEC_OUTPUT_SENSOR_HEAT_COMPENSATED_TEMPERATURE,
    BSEC_OUTPUT_SENSOR_HEAT_COMPENSATED_HUMIDITY,
    BSEC_OUTPUT_RAW_PRESSURE,
    BSEC_OUTPUT_STABILIZATION_STATUS,
    BSEC_OUTPUT_RUN_IN_STATUS,
  };
  bsec_iaq.updateSubscription(outputs, 6, BSEC_SAMPLE_RATE_LP);
  if (bsec_iaq.bsecStatus != BSEC_OK) return 0;

  bsec_load_state();
  bsec_active = true;
  return 1;
}

static void query_bme680_bsec(uint8_t ch, uint8_t, CayenneLPP& lpp) {
  if (!bsec_data_ready) return;
  lpp.addTemperature(ch, bsec_temperature);
  lpp.addRelativeHumidity(ch, bsec_humidity);
  lpp.addBarometricPressure(ch, bsec_pressure_hpa);
  lpp.addAltitude(ch, 44330.0f * (1.0f - powf(bsec_pressure_hpa / (float)TELEM_BME680_SEALEVELPRESSURE_HPA, 0.1903f)));
  lpp.addGenericSensor(ch, (uint16_t)bsec_iaq_val);
  lpp.addAnalogInput(ch, (float)bsec_accuracy);
}
#endif

// ============================================================
// Sensor descriptor table
//
// Each entry maps an I2C address to a sensor's init and query
// functions. Only entries whose ENV_INCLUDE_* guard is defined
// are compiled in. The sentinel at the end keeps the array
// non-empty regardless of which sensors are enabled.
//
// Bosch BMP/BME SDO selects 0x76 or 0x77; probe both.
//
// Ordering here determines channel assignment at runtime:
// the first detected+initialized sensor gets channel 2, the
// next gets channel 3, and so on.
// ============================================================

struct SensorDef {
  uint8_t     address;
  const char* name;
  uint8_t   (*init)(TwoWire* wire, uint8_t address);
  void      (*query)(uint8_t channel, uint8_t sub_channel, CayenneLPP& telemetry);
};

#define TELEM_BOSCH_ALT_ADDR(addr) ((uint8_t)((addr) == 0x76 ? 0x77 : 0x76))
#define TELEM_INA219_ALT_ADDR(addr) ((uint8_t)((addr) == 0x40 ? 0x41 : 0x40))

static const SensorDef SENSOR_TABLE[] = {
#if ENV_INCLUDE_AHTX0
  { TELEM_AHTX_ADDRESS,    "AHT10/AHT20", init_ahtx0,    query_ahtx0    },
#endif
#ifdef ENV_INCLUDE_BME680
  { TELEM_BME680_ADDRESS,                       "BME680",       init_bme680,      query_bme680      },
  { TELEM_BOSCH_ALT_ADDR(TELEM_BME680_ADDRESS), "BME680",       init_bme680,      query_bme680      },
#endif
#if ENV_INCLUDE_BME680_BSEC
  { TELEM_BME680_ADDRESS,                       "BME680+BSEC",  init_bme680_bsec, query_bme680_bsec },
  { TELEM_BOSCH_ALT_ADDR(TELEM_BME680_ADDRESS), "BME680+BSEC",  init_bme680_bsec, query_bme680_bsec },
#endif
#if ENV_INCLUDE_BME280
  { TELEM_BME280_ADDRESS,                       "BME280",       init_bme280,      query_bme280      },
  { TELEM_BOSCH_ALT_ADDR(TELEM_BME280_ADDRESS), "BME280",       init_bme280,      query_bme280      },
#endif
#if ENV_INCLUDE_BMP280
  { TELEM_BMP280_ADDRESS,                       "BMP280",       init_bmp280,      query_bmp280      },
  { TELEM_BOSCH_ALT_ADDR(TELEM_BMP280_ADDRESS), "BMP280",       init_bmp280,      query_bmp280      },
#endif
#if ENV_INCLUDE_BMP3XX
  { TELEM_BMP3XX_ADDRESS,                       "BMP3XX",       init_bmp3xx,      query_bmp3xx      },
  { TELEM_BOSCH_ALT_ADDR(TELEM_BMP3XX_ADDRESS), "BMP3XX",       init_bmp3xx,      query_bmp3xx      },
#endif
#if ENV_INCLUDE_SHTC3
  { 0x70,                  "SHTC3",        init_shtc3,    query_shtc3    },
#endif
#if ENV_INCLUDE_SHT4X
  { TELEM_SHT4X_ADDRESS,   "SHT4X",        init_sht4x,    query_sht4x    },
#endif
#if ENV_INCLUDE_LPS22HB
  { 0x5C,                  "LPS22HB",      init_lps22hb,  query_lps22hb  },
#endif
#if ENV_INCLUDE_INA3221
  { TELEM_INA3221_ADDRESS, "INA3221",      init_ina3221,  query_ina3221  },
#endif
#if ENV_INCLUDE_INA219
  { TELEM_INA219_ADDRESS,  "INA219",       init_ina219,   query_ina219   },
  { TELEM_INA219_ALT_ADDR(TELEM_INA219_ADDRESS), "INA219", init_ina219, query_ina219 },
#endif
#if ENV_INCLUDE_INA260
  { TELEM_INA260_ADDRESS,  "INA260",       init_ina260,   query_ina260   },
#endif
#if ENV_INCLUDE_INA226
  { TELEM_INA226_ADDRESS,  "INA226",       init_ina226,   query_ina226   },
  { TELEM_INA226_ALT_ADDR(TELEM_INA226_ADDRESS), "INA226", init_ina226, query_ina226 },
#endif
#if ENV_INCLUDE_INA228
  { TELEM_INA228_ADDRESS,  "INA228",       init_ina228,   query_ina228   },
#endif
#if ENV_INCLUDE_MLX90614
  { TELEM_MLX90614_ADDRESS,"MLX90614",     init_mlx90614, query_mlx90614 },
#endif
#if ENV_INCLUDE_VL53L0X
  { TELEM_VL53L0X_ADDRESS, "VL53L0X",      init_vl53l0x,  query_vl53l0x  },
#endif
#ifdef ENV_INCLUDE_BMP085
  { 0x77,                  "BMP085",       init_bmp085,   query_bmp085   },
#endif
#if ENV_INCLUDE_RAK12035
  { TELEM_RAK12035_ADDRESS,"RAK12035",     init_rak12035, query_rak12035 },
#endif
#if ENV_INCLUDE_VEML7700
  { VEML7700_I2CADDR_DEFAULT, "VEML7700",     init_veml7700, query_veml7700 },
#endif
  { 0, nullptr, nullptr, nullptr }  // sentinel — keeps the array non-empty
};

#undef TELEM_BOSCH_ALT_ADDR
#undef TELEM_INA219_ALT_ADDR
#ifdef TELEM_INA226_ALT_ADDR
#undef TELEM_INA226_ALT_ADDR
#endif

static const size_t SENSOR_TABLE_SIZE = (sizeof(SENSOR_TABLE) / sizeof(SENSOR_TABLE[0])) - 1;

// ============================================================
// begin() — scan the I2C bus, then initialize only what was
// found. A sensor whose address does not ACK during the scan
// is never touched by a library call, preventing hangs or
// crashes caused by absent or misbehaving hardware.
// ============================================================

bool EnvironmentSensorManager::begin() {
  #if ENV_INCLUDE_GPS
  initBasicGPS();
  #endif

  #if ENV_PIN_SDA && ENV_PIN_SCL
    #ifdef NRF52_PLATFORM
  Wire1.setPins(ENV_PIN_SDA, ENV_PIN_SCL);
  Wire1.setClock(100000);
  Wire1.begin();
    #else
  Wire1.begin(ENV_PIN_SDA, ENV_PIN_SCL, 100000);
    #endif
  MESH_DEBUG_PRINTLN("Second I2C initialized on pins SDA: %d SCL: %d", ENV_PIN_SDA, ENV_PIN_SCL);
  #endif

  // Scan the I2C bus before touching any sensor library.
  bool detected[128] = {};
  scanI2CBus(TELEM_WIRE, detected);

  bool any_i2c_device = false;
  for (uint8_t addr = 0x08; addr < 0x78; addr++) {
    if (detected[addr]) { any_i2c_device = true; break; }
  }

  // Walk the sensor table and initialize only detected devices.
  _active_sensor_count = 0;
  for (size_t i = 0; i < SENSOR_TABLE_SIZE && _active_sensor_count < MAX_ACTIVE_SENSORS; i++) {
    const SensorDef& def = SENSOR_TABLE[i];
    // One static driver instance per type: an alternate address is a fallback, not a second device.
    bool already_active = false;
    for (int j = 0; j < _active_sensor_count; j++) {
      if (_active_sensors[j].query == def.query) { already_active = true; break; }
    }
    if (already_active) continue;
    if (!detected[def.address]) {
      MESH_DEBUG_PRINTLN("%s not detected at I2C address %02X", def.name, def.address);
      continue;
    }
    uint8_t n = def.init(TELEM_WIRE, def.address);
    if (n == 0) {
      MESH_DEBUG_PRINTLN("%s found at %02X but failed to initialize", def.name, def.address);
      continue;
    }
    MESH_DEBUG_PRINTLN("Found %s at address: %02X", def.name, def.address);
    detected[def.address] = false;  // consumed; later entries must not re-claim this device
    for (uint8_t sub = 0; sub < n && _active_sensor_count < MAX_ACTIVE_SENSORS; sub++) {
      _active_sensors[_active_sensor_count++] = { def.query, sub, def.name, def.address };
    }
  }

#ifdef NRF52_PLATFORM
  if (!any_i2c_device) {
    // No device ACKed anywhere on the bus (neither sensor nor RTC/display):
    // disable TWIM to avoid idle peripheral/pull-up draw.
    (TELEM_WIRE)->end();
    telem_wire_stopped = true;
  }
#endif

  return true;
}

// Answers "what is really on this bus?" on a live node, and flags the case that
// actually bites: an address the build's sensor table claims, with nothing
// answering on it (or something else answering, as SHT41 did on INA226's
// default 0x44). Marks each hit with the table name when one matches.
// Append src to dest, or nothing at all if it would not fit whole.
//
// Deliberately NOT built on snprintf's return value: that is the length the
// call WANTED to write, so on truncation it both over-reads the source and
// leaves the write cursor past the NUL that was actually stored. That is
// exactly how the expected-empty list below disappeared -- its first entry
// ("; expected-empty %02X", 19 chars) never fitted the 16-byte scratch buffer,
// so every reply ended mid-word at "expected-empt" and every following address
// was written past the terminator, where nothing would ever read it.
static size_t appendWhole(char* dest, size_t used, size_t max_len, const char* src) {
  size_t len = strlen(src);
  if (used + len + 1 > max_len) return used;
  memcpy(dest + used, src, len + 1);
  return used + len;
}

int EnvironmentSensorManager::scanI2C(char* dest, size_t max_len) {
#ifdef NRF52_PLATFORM
  bool restarted = telem_wire_stopped;
  if (restarted) {
    (TELEM_WIRE)->begin();
    telem_wire_stopped = false;
  }
#endif
  bool found[128] = {};
  scanI2CBus(TELEM_WIRE, found);

  int n = 0;
  size_t used = 0;
  dest[0] = 0;
  for (uint8_t addr = 0x08; addr < 0x78; addr++) {
    if (!found[addr]) continue;
    // The driver that claimed the address; else the table's first candidate, marked
    // with '?' -- several chips share addresses (0x40: INA219/INA226/INA260).
    const char* name = NULL;
    bool claimed = false;
    for (int j = 0; j < _active_sensor_count; j++) {
      if (_active_sensors[j].address == addr) { name = _active_sensors[j].name; claimed = true; break; }
    }
    for (size_t i = 0; !name && i < SENSOR_TABLE_SIZE; i++) {
      if (SENSOR_TABLE[i].address == addr) { name = SENSOR_TABLE[i].name; break; }
    }
    char one[48];
    snprintf(one, sizeof(one), "%s0x%02X%s%s%s", n ? " " : "", addr,
             name ? "=" : "", name ? name : "", (name && !claimed) ? "?" : "");
    used = appendWhole(dest, used, max_len, one);
    n++;
  }

#ifdef NRF52_PLATFORM
  if (restarted && n == 0) {
    (TELEM_WIRE)->end();
    telem_wire_stopped = true;
  }
#endif

  if (n == 0) {
    used = appendWhole(dest, 0, max_len, "no I2C device answered");
  }

  // Addresses the build's sensor table expects but nothing answered on. Bare
  // hex, deduplicated: three entries share 0x76 and the names alone overran the
  // 150 B mesh reply, truncating the part worth reading.
  bool listed[128] = {};
  bool first = true;
  for (size_t i = 0; i < SENSOR_TABLE_SIZE; i++) {
    uint8_t addr = SENSOR_TABLE[i].address;
    if (found[addr] || listed[addr]) continue;
    listed[addr] = true;
    char one[24];
    snprintf(one, sizeof(one), first ? "; expected-empty %02X" : " %02X", addr);
    size_t after = appendWhole(dest, used, max_len, one);
    if (after == used) break;   // out of room: stop rather than skip and mislead
    used = after;
    first = false;
  }
  return n;
}

// ============================================================
// querySensors() — GPS stays on channel 1; each active sensor
// gets the next available channel in the order it was
// initialized.
// ============================================================

bool EnvironmentSensorManager::querySensors(uint8_t requester_permissions, CayenneLPP& telemetry) {
  next_available_channel = TELEM_CHANNEL_SELF + 1;

  #if ENV_INCLUDE_GPS
  if (requester_permissions & TELEM_PERM_LOCATION && _location->isGpsOn()) {
    telemetry.addGPS(TELEM_CHANNEL_SELF, node_lat, node_lon, node_altitude);
  }
  #endif

  if (requester_permissions & TELEM_PERM_ENVIRONMENT) {
    for (int i = 0; i < _active_sensor_count; i++) {
      _active_sensors[i].query(next_available_channel, _active_sensors[i].sub_channel, telemetry);
      next_available_channel++;
    }
  }

  return true;
}


// CUSTOM (TeTeHacko): an INA chip whose shunt `ina.shunt` applies to is active.
bool EnvironmentSensorManager::hasIna226() const {
  for (int j = 0; j < _active_sensor_count; j++) {
    const char* n = _active_sensors[j].name;
    if (n && strcmp(n, "INA226") == 0) return true;
  }
  return false;
}

bool EnvironmentSensorManager::getCharge(uint32_t* out_uah, uint32_t* in_uah, int32_t* ua) const {
  #if ENV_INCLUDE_INA226
  if (!ina_coulomb_on) return false;
  *out_uah = ina_cc.outUah();
  *in_uah = ina_cc.inUah();
  *ua = ina_cc.last_ua;
  return true;
  #else
  (void)out_uah; (void)in_uah; (void)ua;
  return false;
  #endif
}

bool EnvironmentSensorManager::hasShuntIna() const {
  for (int j = 0; j < _active_sensor_count; j++) {
    const char* n = _active_sensors[j].name;
    if (n && (strcmp(n, "INA219") == 0 || strcmp(n, "INA226") == 0 || strcmp(n, "INA3221") == 0)) return true;
  }
  return false;
}

int EnvironmentSensorManager::getNumSettings() const {
  int settings = 0;
  #if ENV_INCLUDE_GPS
    if (gps_detected) settings += 1;  // GPS enablement
  #endif
  if (hasShuntIna()) settings += 1;  // ina.shunt
  if (hasIna226()) settings += 1;    // ina.coulomb
  return settings;
}

const char* EnvironmentSensorManager::getSettingName(int i) const {
  int settings = 0;
  #if ENV_INCLUDE_GPS
    if (gps_detected && i == settings++) {
      return "gps";
    }
  #endif
  if (hasShuntIna() && i == settings++) return "ina.shunt";
  if (hasIna226() && i == settings++) return "ina.coulomb";
  return NULL;
}

const char* EnvironmentSensorManager::getSettingValue(int i) const {
  int settings = 0;
  #if ENV_INCLUDE_GPS
    if (gps_detected && i == settings++) {
      // In duty mode report the mode, not the momentary power state: asleep
      // between syncs is not the same thing as `gps off`, and something that
      // round-trips this value must not silently downgrade the mode.
      if (gps_duty) return "2";
      return _location->isGpsOn() ? "1" : "0";
    }
  #endif
  #if ENV_INCLUDE_INA219 || ENV_INCLUDE_INA226 || ENV_INCLUDE_INA3221
  if (hasShuntIna() && i == settings++) {
    static char buf[16];   // mOhm; 0 = the build's value
    snprintf(buf, sizeof(buf), "%.3f", ina_shunt_mohm);
    return buf;
  }
  #endif
  #if ENV_INCLUDE_INA226
  if (hasIna226() && i == settings++) return ina_coulomb_on ? "1" : "0";
  #endif
  return NULL;
}

bool EnvironmentSensorManager::setSettingValue(const char* name, const char* value) {
  #if ENV_INCLUDE_INA226
  if (strcmp(name, "ina.coulomb") == 0) {
    if (!hasIna226()) return false;
    bool on;
    if (strcmp(value, "1") == 0) on = true;
    else if (strcmp(value, "0") == 0) on = false;
    else return false;
    if (on && !ina_coulomb_on) {
      if (!ina226_coulomb_start()) return false;
      ina_cc.reset();
    } else if (!on && ina_coulomb_on) {
      ina226_coulomb_stop();
    }
    ina_coulomb_on = on;
    return true;
  }
  #endif
  #if ENV_INCLUDE_INA219 || ENV_INCLUDE_INA226 || ENV_INCLUDE_INA3221
  if (strcmp(name, "ina.shunt") == 0) {
    if (!hasShuntIna()) return false;
    // a number of mOhm, 0 = the build's value; atof() alone would take "nan"
    const char* c = value;
    if (!((*c >= '0' && *c <= '9') || *c == '.')) return false;
    float mohm = atof(value);
    if (!(mohm >= 0.0f && mohm <= 10000.0f)) return false;
    ina_shunt_mohm = mohm;
    #if ENV_INCLUDE_INA3221
    for (int i = 0; i < TELEM_INA3221_NUM_CHANNELS; i++) {
      INA3221.setShuntResistance(i, ina_shunt_ohm(TELEM_INA3221_SHUNT_VALUE));
    }
    #endif
    return true;
  }
  #endif
  #if ENV_INCLUDE_GPS
  if (gps_detected && strcmp(name, "gps") == 0) {
    if (strcmp(value, "0") == 0) {
      gps_duty = false;
      stop_gps();
    } else if (strcmp(value, "2") == 0) {
      // Duty cycle: power up now (the clock is volatile, so the first sync is
      // wanted immediately at boot) and let gpsDutyLoop() cut power once the
      // RTC is set. The awake deadline MUST be armed here as well as in the
      // loop -- left at 0 it is already in the past, and the first loop pass
      // would cut GPS before it ever saw a satellite and back off for an hour.
      gps_duty = true;
      gps_wake_at = millis();
      gps_awake_until = millis() + (uint32_t)GPS_DUTY_MAX_AWAKE_SECS * 1000;
      start_gps();
    } else {
      gps_duty = false;
      start_gps();
    }
    return true;
  }
  if (strcmp(name, "gps_interval") == 0) {
    uint32_t interval_seconds = atoi(value);
    gps_update_interval_sec = interval_seconds > 0 ? interval_seconds : 1;
    return true;
  }
  #endif
  return false;  // not supported
}

#if ENV_INCLUDE_GPS
void EnvironmentSensorManager::initBasicGPS() {
  #ifndef PIN_GPS_EN
    MESH_DEBUG_PRINTLN("No GPS wake/reset pin found for this board. Continuing on...");
  #endif

  gps_detected = _location->autoDetect();
  MESH_DEBUG_PRINTLN("%s", gps_detected ? "GPS detected" : "No GPS detected");
}

void EnvironmentSensorManager::start_gps() {
  _location->setGpsOn(true);

#ifndef PIN_GPS_EN
  MESH_DEBUG_PRINTLN("Start GPS is N/A on this board. Actual GPS state unchanged");
#endif
}

// Powers the receiver only around a clock sync (see gps_duty in the header).
//
// The cadence is owned here, not by the provider's `gps period`, because that
// one has no timeout until the first fix ever: a node that never sees the sky
// would keep the receiver (46 mA) powered forever, which is exactly what duty
// exists to avoid. syncTime() (which clears the parser) on every wake, and our
// own timer for when the next wake is due.

// Pull the next duty window forward to now -- see SensorManager::requestLocationRefresh.
void EnvironmentSensorManager::requestLocationRefresh() {
  #if ENV_INCLUDE_GPS
  if (gps_duty && !_location->isGpsOn()) {
    gps_wake_at = millis();
  }
  #endif
}

void EnvironmentSensorManager::gpsDutyLoop() {
  if (!gps_duty) return;

  // int32_t deltas, so the 49-day millis() wrap does not park GPS on (or off)
  // forever -- these repeaters run for months between reboots.
  if (!_location->isGpsOn()) {
    if ((int32_t)(millis() - gps_wake_at) >= 0) {
      start_gps();
      _location->syncTime();  // clears the parser + arms the sync request
      gps_awake_until = millis() + (uint32_t)GPS_DUTY_MAX_AWAKE_SECS * 1000;
      MESH_DEBUG_PRINTLN("gps duty: awake, waiting for fix");
    }
    return;
  }

  if (!_location->waitingTimeSync()) {   // the RTC got set -> nothing left to stay on for
    stop_gps();
    gps_wake_at = millis() + (uint32_t)GPS_DUTY_SYNC_INTERVAL_SECS * 1000;
    MESH_DEBUG_PRINTLN("gps duty: synced, off for %d s", (int)GPS_DUTY_SYNC_INTERVAL_SECS);
  } else if ((int32_t)(millis() - gps_awake_until) >= 0) {
    stop_gps();
    gps_wake_at = millis() + (uint32_t)GPS_DUTY_RETRY_SECS * 1000;
    MESH_DEBUG_PRINTLN("gps duty: no fix in window, retry in %d s", (int)GPS_DUTY_RETRY_SECS);
  }
}

void EnvironmentSensorManager::stop_gps() {
  _location->setGpsOn(false);

#ifndef PIN_GPS_EN
  MESH_DEBUG_PRINTLN("Stop GPS is N/A on this board. Actual GPS state unchanged");
#endif
}
#endif // ENV_INCLUDE_GPS

#if ENV_INCLUDE_GPS || defined(ENV_INCLUDE_BME680_BSEC)
void EnvironmentSensorManager::loop() {
  #if ENV_INCLUDE_INA226
  if (ina_coulomb_on) ina226_coulomb_tick();
  #endif

  #if ENV_INCLUDE_GPS
  static unsigned long next_gps_update = 0;
  _location->loop();
  gpsDutyLoop();
  if ((long)(millis() - next_gps_update) > 0) {

    if (_location->isGpsOn() && _location->hasValidFix()) {
      node_lat = ((double)_location->getLatitude())/1000000.;
      node_lon = ((double)_location->getLongitude())/1000000.;
      MESH_DEBUG_PRINTLN("lat %f lon %f", node_lat, node_lon);
      node_altitude = ((double)_location->getAltitude()) / 1000.0;
      MESH_DEBUG_PRINTLN("lat %f lon %f alt %f", node_lat, node_lon, node_altitude);
    }
    next_gps_update = millis() + (gps_update_interval_sec * 1000);
  }
  #endif
  #if ENV_INCLUDE_BME680_BSEC
  if (bsec_active && bsec_iaq.run()) {
    uint8_t prev_accuracy = bsec_accuracy;
    bsec_temperature  = bsec_iaq.temperature;
    bsec_humidity     = bsec_iaq.humidity;
    bsec_pressure_hpa = bsec_iaq.pressure / 100.0f;
    bsec_iaq_val      = bsec_iaq.iaq;
    bsec_accuracy     = bsec_iaq.iaqAccuracy;
    bsec_data_ready   = true;

    if (bsec_accuracy == 3) {
      if (!bsec_first_save_done) {
        bsec_save_state();
        bsec_last_save_ms = millis();
        bsec_first_save_done = true;
      } else if ((millis() - bsec_last_save_ms) >= BSEC_SAVE_INTERVAL_MS) {
        bsec_save_state();
        bsec_last_save_ms = millis();
      }
    }
  }
  #endif  // ENV_INCLUDE_BME680_BSEC
}
#endif // ENV_INCLUDE_GPS || ENV_INCLUDE_BME680_BSEC
