#include <Arduino.h>
#include "CliArgs.h"
#include "CommonCLI.h"
#include "AtomicFile.h"
#include "TxtDataHelpers.h"
#include "AdvertDataHelpers.h"
#include "BatteryIcon.h"
#include "TxtDataHelpers.h"
#include <RTClib.h>
#ifdef WITH_NRF52_WIRELESS_BRIDGE
#include "bridges/NRF52RadioBridge.h"
#endif
#include <CayenneLPP.h>
#include "LdfuHandover.h"

#ifndef BRIDGE_MAX_BAUD
#define BRIDGE_MAX_BAUD 115200
#endif

// CUSTOM (TeTeHacko): defined by apps that keep the wall clock in retained RAM
// across a soft reset (examples/simple_repeater/main.cpp). Weak, so every build
// that does not links fine and the pointer is simply NULL. `clkreboot` has to
// clear that record or it would undo itself -- see the call site below.
extern "C" void retainedClockInvalidate() __attribute__((weak));

// Believe it or not, this std C function is busted on some platforms!
static uint32_t _atoi(const char* sp) {
  uint32_t n = 0;
  while (*sp && *sp >= '0' && *sp <= '9') {
    n *= 10;
    n += (*sp++ - '0');
  }
  return n;
}

static bool isValidName(const char *n) {
  while (*n) {
    if (*n == '[' || *n == ']' || *n == '\\' || *n == ':' || *n == ',' || *n == '?' || *n == '*') return false;
    n++;
  }
  return true;
}

void CommonCLI::loadPrefs(FILESYSTEM* fs) {
  AtomicFile::cleanup(fs, "/prefs.json");
  if (fs->exists("/prefs.json")) {
#if defined(RP2040_PLATFORM)
    File file = fs->open("/prefs.json", "r");
#else
    File file = fs->open("/prefs.json");
#endif
    if (file) {
      _prefs->loadSerial(file);   // new Serial prefs
      file.close();
    }
  } else if (fs->exists("/com_prefs")) {
    loadPrefsInt(fs, "/com_prefs");
    if (savePrefs(fs)) {  // save to new Serial prefs
  //    fs->remove("/com_prefs");  // remove old
    }
  }
}

void CommonCLI::loadPrefsInt(FILESYSTEM* fs, const char* filename) {  // Legacy prefs loader
#if defined(RP2040_PLATFORM)
  File file = fs->open(filename, "r");
#else
  File file = fs->open(filename);
#endif
  if (file) {
    uint8_t pad[8];

    file.read((uint8_t *)&_prefs->airtime_factor, sizeof(_prefs->airtime_factor));    // 0
    file.read((uint8_t *)&_prefs->node_name, sizeof(_prefs->node_name));              // 4
    file.read(pad, 4);                                                                // 36
    file.read((uint8_t *)&_prefs->node_lat, sizeof(_prefs->node_lat));                // 40
    file.read((uint8_t *)&_prefs->node_lon, sizeof(_prefs->node_lon));                // 48
    file.read((uint8_t *)&_prefs->password[0], sizeof(_prefs->password));             // 56
    file.read((uint8_t *)&_prefs->freq, sizeof(_prefs->freq));                        // 72
    file.read((uint8_t *)&_prefs->tx_power_dbm, sizeof(_prefs->tx_power_dbm));        // 76
    file.read((uint8_t *)&_prefs->disable_fwd, sizeof(_prefs->disable_fwd));          // 77
    file.read((uint8_t *)&_prefs->advert_interval, sizeof(_prefs->advert_interval));  // 78
    file.read(pad, 1);                                                                // 79 : 1 byte unused (was rx_boosted_gain in v1.14.1, moved to end for upgrade compat)
    file.read((uint8_t *)&_prefs->rx_delay_base, sizeof(_prefs->rx_delay_base));      // 80
    file.read((uint8_t *)&_prefs->tx_delay_factor, sizeof(_prefs->tx_delay_factor));  // 84
    file.read((uint8_t *)&_prefs->guest_password[0], sizeof(_prefs->guest_password)); // 88
    file.read((uint8_t *)&_prefs->direct_tx_delay_factor, sizeof(_prefs->direct_tx_delay_factor)); // 104
    file.read(pad, 4); // 108 : 4 bytes unused
    file.read((uint8_t *)&_prefs->sf, sizeof(_prefs->sf));                                         // 112
    file.read((uint8_t *)&_prefs->cr, sizeof(_prefs->cr));                                         // 113
    file.read((uint8_t *)&_prefs->allow_read_only, sizeof(_prefs->allow_read_only));               // 114
    file.read((uint8_t *)&_prefs->multi_acks, sizeof(_prefs->multi_acks));                         // 115
    file.read((uint8_t *)&_prefs->bw, sizeof(_prefs->bw));                                         // 116
    file.read((uint8_t *)&_prefs->agc_reset_interval, sizeof(_prefs->agc_reset_interval));         // 120
    file.read((uint8_t *)&_prefs->path_hash_mode, sizeof(_prefs->path_hash_mode));                 // 121
    file.read((uint8_t *)&_prefs->loop_detect, sizeof(_prefs->loop_detect));                       // 122
    file.read(pad, 1);                                                                             // 123
    file.read((uint8_t *)&_prefs->flood_max, sizeof(_prefs->flood_max));                           // 124
    file.read((uint8_t *)&_prefs->flood_advert_interval, sizeof(_prefs->flood_advert_interval));   // 125
    file.read((uint8_t *)&_prefs->interference_threshold, sizeof(_prefs->interference_threshold)); // 126
    file.read((uint8_t *)&_prefs->bridge_enabled, sizeof(_prefs->bridge_enabled));                 // 127
    file.read((uint8_t *)&_prefs->bridge_delay, sizeof(_prefs->bridge_delay));                     // 128
    file.read((uint8_t *)&_prefs->bridge_pkt_src, sizeof(_prefs->bridge_pkt_src));                 // 130
    file.read((uint8_t *)&_prefs->bridge_baud, sizeof(_prefs->bridge_baud));                       // 131
    file.read((uint8_t *)&_prefs->bridge_channel, sizeof(_prefs->bridge_channel));                 // 135
    file.read((uint8_t *)&_prefs->bridge_secret, sizeof(_prefs->bridge_secret));                   // 136
    file.read((uint8_t *)&_prefs->powersaving_enabled, sizeof(_prefs->powersaving_enabled));       // 152
    file.read(pad, 3);                                                                             // 153
    file.read((uint8_t *)&_prefs->gps_enabled, sizeof(_prefs->gps_enabled));                       // 156
    file.read((uint8_t *)&_prefs->gps_interval, sizeof(_prefs->gps_interval));                     // 157
    file.read((uint8_t *)&_prefs->advert_loc_policy, sizeof (_prefs->advert_loc_policy));          // 161
    file.read((uint8_t *)&_prefs->discovery_mod_timestamp, sizeof(_prefs->discovery_mod_timestamp)); // 162
    file.read((uint8_t *)&_prefs->adc_multiplier, sizeof(_prefs->adc_multiplier));                 // 166
    file.read((uint8_t *)_prefs->owner_info, sizeof(_prefs->owner_info));                          // 170
    file.read((uint8_t *)&_prefs->rx_boosted_gain, sizeof(_prefs->rx_boosted_gain));               // 290
    file.read((uint8_t *)&_prefs->flood_max_unscoped, sizeof(_prefs->flood_max_unscoped));         // 291
    file.read((uint8_t *)&_prefs->flood_max_advert, sizeof(_prefs->flood_max_advert));             // 292
    file.read((uint8_t *)&_prefs->radio_fem_rxgain, sizeof(_prefs->radio_fem_rxgain));             // 293
    file.read((uint8_t *)&_prefs->cad_enabled, sizeof(_prefs->cad_enabled));                       // 294
    // next: 295

    // sanitise bad pref values
    _prefs->rx_delay_base = constrain(_prefs->rx_delay_base, 0, 20.0f);
    _prefs->tx_delay_factor = constrain(_prefs->tx_delay_factor, 0, 2.0f);
    _prefs->direct_tx_delay_factor = constrain(_prefs->direct_tx_delay_factor, 0, 2.0f);
    _prefs->airtime_factor = constrain(_prefs->airtime_factor, 0, 9.0f);
    _prefs->freq = constrain(_prefs->freq, 150.0f, 2500.0f);
    _prefs->bw = constrain(_prefs->bw, 7.8f, 500.0f);
    _prefs->sf = constrain(_prefs->sf, 5, 12);
    _prefs->cr = constrain(_prefs->cr, 5, 8);
    _prefs->tx_power_dbm = constrain(_prefs->tx_power_dbm, -9, 30);
    _prefs->multi_acks = constrain(_prefs->multi_acks, 0, 1);
    _prefs->adc_multiplier = constrain(_prefs->adc_multiplier, 0.0f, 10.0f);
    _prefs->path_hash_mode = constrain(_prefs->path_hash_mode, 0, 2);   // NOTE: mode 3 reserved for future

    // sanitise bad bridge pref values
    _prefs->bridge_enabled = constrain(_prefs->bridge_enabled, 0, 1);
    _prefs->bridge_delay = constrain(_prefs->bridge_delay, 0, 10000);
    _prefs->bridge_pkt_src = constrain(_prefs->bridge_pkt_src, 0, 1);
    _prefs->bridge_baud = constrain(_prefs->bridge_baud, 9600, BRIDGE_MAX_BAUD);
    _prefs->bridge_channel = constrain(_prefs->bridge_channel, 0, 14);

    _prefs->powersaving_enabled = constrain(_prefs->powersaving_enabled, 0, 1);

    _prefs->gps_enabled = constrain(_prefs->gps_enabled, 0, 2);  // 0 off, 1 on, 2 duty cycle
    _prefs->advert_loc_policy = constrain(_prefs->advert_loc_policy, 0, 2);

    // sanitise settings
    _prefs->rx_boosted_gain = constrain(_prefs->rx_boosted_gain, 0, 1); // boolean
    _prefs->radio_fem_rxgain = constrain(_prefs->radio_fem_rxgain, 0, 1); // boolean
    _prefs->radio_fem_txgain = constrain(_prefs->radio_fem_txgain, 0, 1); // boolean
    _prefs->cad_enabled = constrain(_prefs->cad_enabled, 0, 1); // boolean

    file.close();
  }
}

bool CommonCLI::savePrefs(FILESYSTEM* fs) {
  bool ok = AtomicFile::write(fs, "/prefs.json", [&](File& file) {
    return _prefs->saveSerial(file);
  });
  if (!ok) saveFailed();   // CUSTOM (TeTeHacko): see SaveReport
  return ok;
}

#define MIN_LOCAL_ADVERT_INTERVAL   60

void CommonCLI::savePrefs() {
  if (_prefs->advert_interval * 2 < MIN_LOCAL_ADVERT_INTERVAL) {
    _prefs->advert_interval = 0;  // turn it off, now that device has been manually configured
  }
  _callbacks->savePrefs();
  _prefs->clearDirty();
}

// Rozpočet na jméno pro současné nastavení advertu. Staví prázdný builder
// a ptá se JEHO, ať `set`, `get` i samotný advert počítají z jednoho místa --
// druhá kopie toho výpočtu už jednou zapomněla na FEAT1/FEAT2.
size_t CommonCLI::nameBudget() const {
  if (_prefs->advert_loc_policy == ADVERT_LOC_NONE) {
    return AdvertDataBuilder(ADV_TYPE_NONE).nameBudget();
  }
  return AdvertDataBuilder(ADV_TYPE_NONE, NULL, 0.0, 0.0).nameBudget();
}

// Name as it goes on the air: the configured name, plus the solar marker and
// either a charge level or the external-power glyph. Returns the bare name in
// every other case -- an indicator that does not fit is dropped whole rather
// than letting the UTF-8 clamp eat half of it silently.
const char* CommonCLI::advertName(size_t budget) {
  if (!_prefs->batt_icon) return _prefs->node_name;

  size_t nlen = strlen(_prefs->node_name);
  if (!mesh::battIconFits(nlen, budget)) return _prefs->node_name;

  char glyph[8];
  if (_board->isExternalPowered()) {
    // On USB the cell (if any) is being charged and VBAT reads the charger,
    // not the battery -- a level drawn from it would be fiction.
    StrHelper::strncpy(glyph, BATT_ICON_EXTERNAL, sizeof(glyph));
  } else {
    uint16_t mv = _board->getBattMilliVolts();
    if (mv == 0) return _prefs->node_name;   // board has no battery sense
    uint16_t lo = _prefs->batt_icon_lo ? _prefs->batt_icon_lo : BATT_ICON_LO_MV;
    uint16_t hi = _prefs->batt_icon_hi ? _prefs->batt_icon_hi : BATT_ICON_HI_MV;
    _batt_level = mesh::battIconLevel(_batt_level, mv, lo, hi,
                                      mesh::battIconLevels(), BATT_ICON_HYST_MV);
    mesh::battIconGlyph(glyph, _batt_level);
  }

  StrHelper::strncpy(_adv_name, _prefs->node_name, sizeof(_adv_name));
  strncat(_adv_name, BATT_ICON_MARKER, sizeof(_adv_name) - strlen(_adv_name) - 1);
  strncat(_adv_name, glyph, sizeof(_adv_name) - strlen(_adv_name) - 1);
  return _adv_name;
}

uint8_t CommonCLI::buildAdvertData(uint8_t node_type, uint8_t* app_data) {
  // Builder se postaví bez jména, protože rozpočet na jméno závisí na tom, co
  // v něm už je (poloha, případné FEAT). Teprve pak se jméno doplní -- jinak
  // by se remainder musel počítat podruhé jinde a rozejít se s encodeTo().
  if (_prefs->advert_loc_policy == ADVERT_LOC_NONE) {
    AdvertDataBuilder builder(node_type);
    builder.setName(advertName(builder.nameBudget()));
    return builder.encodeTo(app_data);
  } else if (_prefs->advert_loc_policy == ADVERT_LOC_SHARE && (_sensors->node_lat != 0 || _sensors->node_lon != 0)) {
    // No GPS fix yet (or no GPS in this build) leaves 0,0: fall back to the configured position.
    AdvertDataBuilder builder(node_type, NULL, _sensors->node_lat, _sensors->node_lon);
    builder.setName(advertName(builder.nameBudget()));
    return builder.encodeTo(app_data);
  } else {
    AdvertDataBuilder builder(node_type, NULL, _prefs->node_lat, _prefs->node_lon);
    builder.setName(advertName(builder.nameBudget()));
    return builder.encodeTo(app_data);
  }
}

// CayenneLPP data-payload size (bytes) for a given type; -1 if unknown.
// Lets `sensor read` skip a field it doesn't surface without losing sync
// (silently dropping the rest of the buffer).
static int cayenne_lpp_size(uint8_t type) {
  switch (type) {
    case LPP_DIGITAL_INPUT: case LPP_DIGITAL_OUTPUT: case LPP_PRESENCE:
    case LPP_RELATIVE_HUMIDITY: case LPP_PERCENTAGE: case LPP_SWITCH:
      return 1;
    case LPP_ANALOG_INPUT: case LPP_ANALOG_OUTPUT: case LPP_LUMINOSITY:
    case LPP_TEMPERATURE: case LPP_BAROMETRIC_PRESSURE: case LPP_VOLTAGE:
    case LPP_CURRENT: case LPP_ALTITUDE: case LPP_CONCENTRATION:
    case LPP_POWER: case LPP_DIRECTION:
      return 2;
    case LPP_COLOUR:
      return 3;
    case LPP_GENERIC_SENSOR: case LPP_FREQUENCY: case LPP_DISTANCE:
    case LPP_ENERGY: case LPP_UNIXTIME:
      return 4;
    case LPP_ACCELEROMETER: case LPP_GYROMETER:
      return 6;
    case LPP_GPS:
      return LPP_GPS_SIZE;
    default:
      return -1;
  }
}

void CommonCLI::handleCommand(uint32_t sender_timestamp, char* command, char* reply) {
    if (_prefs->getRadioPrefs()->handleCommand(command, sender_timestamp, reply)) {   // is a radio CLI command?
      if (_prefs->getRadioPrefs()->isDirty()) { savePrefs(); }
      return;
    }
    // hook for variant-specific CLI processing
    if (_board->handleCommand(command, sender_timestamp, reply)) {
      if (_prefs->isDirty()) { savePrefs(); }
      return;
    }

    if (memcmp(command, "poweroff", 8) == 0 || memcmp(command, "shutdown", 8) == 0) {
      _board->powerOff();  // doesn't return
    } else if (memcmp(command, "reboot", 6) == 0) {
      _board->reboot();  // doesn't return
    } else if (memcmp(command, "clkreboot", 9) == 0) {
      // Reset clock. On a volatile clock this write is redundant -- the reboot
      // re-runs the constructor, which seeds the same value -- but on a battery
      // backed I2C RTC it really does rewrite the chip, so it must not put the
      // year 2024 there. This is also the ONLY way to move a clock BACKWARDS:
      // `time` and `clock sync` both refuse to, so an over-set clock can only be
      // fixed by resetting it here and setting it again.
      //
      // The retained-RAM copy has to die with it. Otherwise the reboot restores
      // the very value being thrown away here, and the command silently does
      // nothing on exactly the nodes that keep their clock across a reset.
      if (retainedClockInvalidate) retainedClockInvalidate();
      getRTCClock()->setCurrentTime(FIRMWARE_BUILD_EPOCH);
      _board->reboot();  // doesn't return
     } else if (memcmp(command, "advert.zerohop", 14) == 0 && (command[14] == 0 || command[14] == ' ')) {
      // send zerohop advert
      _callbacks->sendSelfAdvertisement(1500, false);  // longer delay, give CLI response time to be sent first
      strcpy(reply, "OK - zerohop advert sent");
    } else if (memcmp(command, "advert", 6) == 0) {
      // send flood advert
      _callbacks->sendSelfAdvertisement(1500, true);  // longer delay, give CLI response time to be sent first
      strcpy(reply, "OK - Advert sent");
    } else if (memcmp(command, "clock sync", 10) == 0) {
      uint32_t curr = getRTCClock()->getCurrentTime();
      if (sender_timestamp > curr) {
        getRTCClock()->setCurrentTime(sender_timestamp + 1);
        CommonGpsPrefs::onClockSetManually(*_sensors);
        uint32_t now = getRTCClock()->getCurrentTime();
        DateTime dt = DateTime(now);
        sprintf(reply, "OK - clock set: %02d:%02d - %d/%d/%d UTC", dt.hour(), dt.minute(), dt.day(), dt.month(), dt.year());
      } else {
        strcpy(reply, "ERR: clock cannot go backwards");
      }
    } else if (const char* ldfu_args = Ldfu::commandArgs(command)) {   // start ldfu ota [MHz] [token]  HW-UNVERIFIED: radio transfer through the LDFU bootloader
      if (!_board->startLdfuOTA(ldfu_args, reply)) {
        strcpy(reply, "ERR: LDFU is not supported on this board");
      }
    } else if (memcmp(command, "start ota", 9) == 0) {
#ifdef WITH_NRF52_WIRELESS_BRIDGE
      _callbacks->setBridgeState(false);  // release RADIO before SoftDevice takes it over
#endif
      if (!_board->startOTAUpdate(_prefs->node_name, reply)) {
        strcpy(reply, "Error");
#ifdef WITH_NRF52_WIRELESS_BRIDGE
        _callbacks->setBridgeState(_prefs->bridge_enabled);  // no OTA, resume bridging
#endif
      }
#ifdef WITH_NRF52_WIRELESS_BRIDGE
      else if (memcmp(reply, "ERR", 3) == 0) {   // refused without a restart (LDFU bootloader)
        _callbacks->setBridgeState(_prefs->bridge_enabled);
      }
#endif
    } else if (memcmp(command, "clock", 5) == 0) {
      uint32_t now = getRTCClock()->getCurrentTime();
      DateTime dt = DateTime(now);
      // CUSTOM (TeTeHacko): the epoch goes on the end. The human part is minutes
      // only, so a host comparing its own clock against this one cannot see a
      // difference smaller than a minute -- meaning it cannot tell a node that is
      // 40 s out from one that is exact, and has to leave a >59 s deadband. The
      // epoch makes the comparison exact. Appended, so anything that only reads
      // or prints the reply is unaffected.
      sprintf(reply, "%02d:%02d - %d/%d/%d UTC (epoch %u)", dt.hour(), dt.minute(),
              dt.day(), dt.month(), dt.year(), (unsigned) now);
    } else if (memcmp(command, "time ", 5) == 0) {  // set time (to epoch seconds)
      uint32_t secs = _atoi(&command[5]);
      uint32_t curr = getRTCClock()->getCurrentTime();
      if (secs > curr) {
        getRTCClock()->setCurrentTime(secs);
        CommonGpsPrefs::onClockSetManually(*_sensors);
        uint32_t now = getRTCClock()->getCurrentTime();
        DateTime dt = DateTime(now);
        sprintf(reply, "OK - clock set: %02d:%02d - %d/%d/%d UTC", dt.hour(), dt.minute(), dt.day(), dt.month(), dt.year());
      } else {
        strcpy(reply, "(ERR: clock cannot go backwards)");
      }
    } else if (memcmp(command, "neighbors", 9) == 0) {
      _callbacks->formatNeighborsReply(reply);
    } else if (memcmp(command, "neighbor.remove ", 16) == 0) {
      const char* hex = &command[16];
      uint8_t pubkey[PUB_KEY_SIZE];
      int hex_len = min((int)strlen(hex), PUB_KEY_SIZE*2);
      int pubkey_len = hex_len / 2;
      if (mesh::Utils::fromHex(pubkey, pubkey_len, hex)) {
        _callbacks->removeNeighbor(pubkey, pubkey_len);
        strcpy(reply, "OK");
      } else {
        strcpy(reply, "ERR: bad pubkey");
      }
    } else if (memcmp(command, "tempradio ", 10) == 0) {
      StrHelper::strncpy(tmp, &command[10], sizeof(tmp));
      const char *parts[5];
      int num = mesh::Utils::parseTextParts(tmp, parts, 5);
      float freq = 0, bw = 0;
      long sf_l = 0, cr_l = 0, mins_l = 0;
      if (num == 5 && cli_args::parseFloat(parts[0], 150.0f, 2500.0f, &freq) &&
          cli_args::parseFloat(parts[1], 7.0f, 500.0f, &bw) &&
          cli_args::parseInt(parts[2], 5, 12, &sf_l) && cli_args::parseInt(parts[3], 5, 8, &cr_l) &&
          cli_args::parseInt(parts[4], 1, 10080, &mins_l)) {
        uint8_t sf = sf_l, cr = cr_l;
        int temp_timeout_mins = mins_l;
        _callbacks->applyTempRadioParams(freq, bw, sf, cr, temp_timeout_mins);
        sprintf(reply, "OK - temp params for %d mins", temp_timeout_mins);
      } else {
        strcpy(reply, "Error, invalid params");
      }
    } else if (memcmp(command, "password ", 9) == 0) {
      // change admin password
      char pw[sizeof(_prefs->password)];
      StrHelper::strncpy(pw, &command[9], sizeof(pw));
      if (strcmp(pw, _prefs->guest_password) == 0 || (_prefs->ro_password[0] && strcmp(pw, _prefs->ro_password) == 0)) {
        strcpy(reply, "Error, must differ from guest and ro passwords");
      } else {
        strcpy(_prefs->password, pw);
        savePrefs();
        sprintf(reply, "password now: ");
        StrHelper::strncpy(&reply[14], _prefs->password, 160-15);   // echo back just to let admin know for sure!!
      }
    } else if (memcmp(command, "clear stats", 11) == 0) {
      _callbacks->clearStats();
      strcpy(reply, "(OK - stats reset)");
    } else if (memcmp(command, "get ", 4) == 0) {
      handleGetCmd(sender_timestamp, command, reply);
    } else if (memcmp(command, "set ", 4) == 0) {
      handleSetCmd(sender_timestamp, command, reply);
    } else if (sender_timestamp == 0 && strcmp(command, "erase") == 0) {
      bool s = _callbacks->formatFileSystem();
      sprintf(reply, "File system erase: %s", s ? "OK" : "Err");
    } else if (memcmp(command, "ver", 3) == 0) {
      sprintf(reply, "%s (Build: %s)", _callbacks->getFirmwareVer(), _callbacks->getBuildDate());
    } else if (memcmp(command, "board", 5) == 0) {
      sprintf(reply, "%s", _board->getManufacturerName());
    } else if (strcmp(command, "power") == 0) {
      const char* usb_state = _board->hasUsbPowerDetect()
                                  ? (_board->isUsbPowered() ? "yes" : "no")
                                  : "n/a";
      const char* solar_state = _board->hasSolarChargerDetect()
                                    ? (_board->isSolarChargerActive() ? "yes" : "no")
                                    : "n/a";
      snprintf(reply, 160, "batt:%u mV usb:%s solar_chg:%s ext:%s charger:%s",
              (unsigned)_board->getBattMilliVolts(),
              usb_state,
              solar_state,
              _board->isExternalPowered() ? "yes" : "no",
              _board->isChargerActive() ? "yes" : "no");
    } else if (memcmp(command, "sensor get ", 11) == 0) {
      const char* key = command + 11;
      const char* val = _sensors->getSettingByKey(key);
      if (val != NULL) {
        sprintf(reply, "> %s", val);
      } else {
        strcpy(reply, "null");
      }
    } else if (memcmp(command, "sensor set ", 11) == 0) {
      StrHelper::strncpy(tmp, &command[11], sizeof(tmp));
      const char *parts[2];
      int num = mesh::Utils::parseTextParts(tmp, parts, 2, ' ');
      const char *key = (num > 0) ? parts[0] : "";
      const char *value = (num > 1) ? parts[1] : "null";
      if (_sensors->setSettingValue(key, value)) {
        if (strcmp(key, "ina.shunt") == 0) {   // CUSTOM (TeTeHacko): survives a reboot
          _prefs->ina_shunt_mohm = atof(value);
          savePrefs();
        }
        if (strcmp(key, "ina.coulomb") == 0) {   // CUSTOM (TeTeHacko): survives a reboot
          _prefs->ina_coulomb = (value[0] == '1') ? 1 : 0;
          savePrefs();
        }
        strcpy(reply, "ok");
      } else {
        strcpy(reply, "can't find custom var");
      }
    } else if (memcmp(command, "sensor list", 11) == 0) {
      char* dp = reply;
      int start = 0;
      int end = _sensors->getNumSettings();
      if (strlen(command) > 11) {
        start = _atoi(command+12);
      }
      if (start >= end) {
        strcpy(reply, "no custom var");
      } else {
        const int reply_max = 160;    // callers pass a 160-byte reply buffer
        const int next_reserve = 16;  // room for "... next:NNN"
        sprintf(dp, "%d vars\n", end);
        dp = strchr(dp, 0);
        int i;
        for (i = start; i < end; i++) {
          const char* name = _sensors->getSettingName(i);
          const char* value = _sensors->getSettingValue(i);
          if (name == NULL) name = "?";
          if (value == NULL) value = "";
          int room = reply_max - next_reserve - (int)(dp - reply);
          int need = snprintf(NULL, 0, "%s=%s\n", name, value);
          if (need >= room && i > start) break;   // continue on the next page
          snprintf(dp, room, "%s=%s\n", name, value);   // a single oversized entry is truncated
          dp = strchr(dp, 0);
          if (need >= room) { i++; break; }
        }
        if (i < end) {
          snprintf(dp, reply_max - (int)(dp - reply), "... next:%d", i);
        } else if (dp > reply && *(dp-1) == '\n') {
          *(dp-1) = 0; // remove last CR
        }
      }
    } else if (memcmp(command, "i2c", 3) == 0) {
      // Live bus scan. `sensor read` only shows what got initialised, so a
      // sensor that is absent and one whose address is wrong look identical
      // there; this separates the two.
      // 150 = what one LoRa packet carries, i.e. the smallest reply buffer any
      // caller of CommonCLI passes (the local console's is far bigger, but
      // CommonCLI is not told which one it got).
      int n = _sensors->scanI2C(reply, 150);
      if (n < 0) strcpy(reply, "no I2C bus on this build");
    } else if (memcmp(command, "sensor read", 11) == 0) {
      // Decode the live telemetry (the same CayenneLPP payload sent over the
      // mesh) into a human-readable line. `sensor list` only exposes settings
      // (e.g. gps on/off), never the measured values; this lets a console or
      // bridge pull temperature, humidity, voltage, etc. as plain text.
      CayenneLPP lpp(128);
      lpp.reset();
      // Mirror the node's own mesh telemetry so `sensor read` reflects reality:
      // battery voltage + attached I2C sensors + built-in MCU temperature. Note
      // the two temperatures (ambient sensor vs MCU) sit on different LPP
      // channels, so each field below is keyed by channel to keep them distinct.
      lpp.addVoltage(TELEM_CHANNEL_SELF, _board->getBattMilliVolts() / 1000.0f);
      _sensors->querySensors(0xFF, lpp);
      float mcu_temp = _board->getMCUTemperature();
      if (!isnan(mcu_temp)) lpp.addTemperature(TELEM_CHANNEL_SELF, mcu_temp);

      const uint8_t* b = lpp.getBuffer();
      int sz = lpp.getSize();
      const int CAP = 158;   // reply buffer is ~160 bytes on all callers
      char* dp = reply;
      *dp = 0;
      int k = 0;
      while (k + 2 <= sz && (CAP - (int)(dp - reply)) > 44) {
        uint8_t ch = b[k];
        uint8_t type = b[k + 1];
        int dsz = cayenne_lpp_size(type);
        if (dsz < 0 || k + 2 + dsz > sz) break;   // unknown type / truncated -> stop cleanly
        const uint8_t* d = &b[k + 2];
        int rem = CAP - (int)(dp - reply);
        switch (type) {
          case LPP_TEMPERATURE:
            snprintf(dp, rem, "temperature.%d=%s ", ch, StrHelper::ftoa((int16_t)((d[0]<<8)|d[1]) / 10.0f)); break;
          case LPP_RELATIVE_HUMIDITY:
            snprintf(dp, rem, "humidity.%d=%s ", ch, StrHelper::ftoa(d[0] / 2.0f)); break;
          case LPP_BAROMETRIC_PRESSURE:
            snprintf(dp, rem, "pressure.%d=%s ", ch, StrHelper::ftoa((uint16_t)((d[0]<<8)|d[1]) / 10.0f)); break;
          case LPP_VOLTAGE:
            snprintf(dp, rem, "voltage.%d=%s ", ch, StrHelper::ftoa((uint16_t)((d[0]<<8)|d[1]) / 100.0f)); break;
          case LPP_CURRENT:
            snprintf(dp, rem, "current.%d=%s ", ch, StrHelper::ftoa((uint16_t)((d[0]<<8)|d[1]) / 1000.0f)); break;
          case LPP_POWER:
            snprintf(dp, rem, "power.%d=%d ", ch, (int)(uint16_t)((d[0]<<8)|d[1])); break;
          case LPP_PERCENTAGE:
            snprintf(dp, rem, "percent.%d=%d ", ch, (int)d[0]); break;
          case LPP_ALTITUDE:
            snprintf(dp, rem, "altitude.%d=%d ", ch, (int)(int16_t)((d[0]<<8)|d[1])); break;
          case LPP_ANALOG_INPUT:
            snprintf(dp, rem, "analog.%d=%s ", ch, StrHelper::ftoa((int16_t)((d[0]<<8)|d[1]) / 100.0f)); break;
          case LPP_LUMINOSITY:
            snprintf(dp, rem, "lux.%d=%d ", ch, (int)(uint16_t)((d[0]<<8)|d[1])); break;
          case LPP_GPS: {
            int32_t lat = ((int32_t)d[0]<<16)|(d[1]<<8)|d[2];
            int32_t lon = ((int32_t)d[3]<<16)|(d[4]<<8)|d[5];
            int32_t alt = ((int32_t)d[6]<<16)|(d[7]<<8)|d[8];
            if (lat & 0x800000) lat |= 0xFF000000;  // sign-extend 24-bit
            if (lon & 0x800000) lon |= 0xFF000000;
            if (alt & 0x800000) alt |= 0xFF000000;
            snprintf(dp, rem, "gps.%d=", ch); dp = strchr(dp, 0);
            snprintf(dp, CAP-(int)(dp-reply), "%s,", StrHelper::ftoa(lat / 10000.0f)); dp = strchr(dp, 0);
            snprintf(dp, CAP-(int)(dp-reply), "%s,", StrHelper::ftoa(lon / 10000.0f)); dp = strchr(dp, 0);
            snprintf(dp, CAP-(int)(dp-reply), "%s ", StrHelper::ftoa(alt / 100.0f)); break;
          }
          default: break;   // known size but not surfaced -> skip (already advanced)
        }
        dp = strchr(dp, 0);
        k += 2 + dsz;
      }
      if (dp == reply) {
        strcpy(reply, "no telemetry");
      } else if (*(dp-1) == ' ') {
        *(dp-1) = 0;  // trim trailing space
      }
#if ENV_INCLUDE_GPS == 1
    } else if (memcmp(command, "gps duty", 8) == 0) {
      // Power GPS only around a clock sync. For a node that runs GPS purely for
      // the (volatile) RTC this is the same service at a fraction of the power;
      // position keeps coming from prefs, see `set advert.loc`. Duty owns the cadence,
      // so a `gps period` left over would fight it.
      if (_sensors->setSettingValue("gps", "2")) {
        _prefs->getGpsPrefs()->setGpsPeriod(*_sensors, 0);
        _prefs->gps_enabled = 2;
        savePrefs();
        strcpy(reply, "OK");
      } else {
        strcpy(reply, "Error, gps toggle not found");
      }
    } else if (strcmp(command, "gps") == 0 && _prefs->gps_enabled == 2) {
      // Duty cycle: the receiver is off most of the time BY DESIGN, so the
      // generic "on, inactive" would read as a dead GPS. Say which.
      LocationProvider * l = _sensors->getLocationProvider();
      if (l != NULL) {
        sprintf(reply, "> duty, %s, %s, %ld sats",
          l->isActive() ? "awake" : "asleep",
          l->hasValidFix() ? "fix" : "no fix",
          l->satellitesCount());
      } else {
        strcpy(reply, "Error, gps provider not found");
      }
#endif
    } else if (_prefs->getGpsPrefs()->handleCommand(command, *_sensors, reply)) {
      if (_prefs->getGpsPrefs()->isDirty()) savePrefs();
    } else if (memcmp(command, "region", 6) == 0) {
      handleRegionCmd(command, reply);
#if ENV_INCLUDE_GPS == 1
    } else if (memcmp(command, "gps setloc", 10) == 0) {
      _prefs->node_lat = _sensors->node_lat;
      _prefs->node_lon = _sensors->node_lon;
      _prefs->getGpsPrefs()->applyGuardReference(*_sensors);
      savePrefs();
      _callbacks->onNodeConfigChanged();
      strcpy(reply, "OK");
    } else if (memcmp(command, "gps advert", 10) == 0) {
      if (strlen(command) == 10) {
        switch (_prefs->advert_loc_policy) {
          case ADVERT_LOC_NONE:
            strcpy(reply, "> none");
            break;
          case ADVERT_LOC_PREFS:
            strcpy(reply, "> prefs");
            break;
          case ADVERT_LOC_SHARE:
            strcpy(reply, "> share");
            break;
          default:
            strcpy(reply, "Error, invalid policy");
        }
      } else if (memcmp(command+11, "none", 4) == 0) {
        _prefs->advert_loc_policy = ADVERT_LOC_NONE;
        savePrefs();
        strcpy(reply, "OK");
      } else if (memcmp(command+11, "share", 5) == 0) {
        _prefs->advert_loc_policy = ADVERT_LOC_SHARE;
        savePrefs();
        strcpy(reply, "OK");
      } else if (memcmp(command+11, "prefs", 5) == 0) {
        _prefs->advert_loc_policy = ADVERT_LOC_PREFS;
        savePrefs();
        strcpy(reply, "OK");
      } else {
        strcpy(reply, "Error, invalid policy");
      }
#endif
    } else if (memcmp(command, "powersaving on", 14) == 0) {
#if defined(NRF52_PLATFORM)
      _prefs->powersaving_enabled = 1;
      savePrefs();
      strcpy(reply, "on - Immediate effect");
#elif defined(ESP32) && !defined(WITH_BRIDGE)
      _prefs->powersaving_enabled = 1;
      savePrefs();
      strcpy(reply, "on - After 2 minutes");
#elif defined(WITH_BRIDGE)
      strcpy(reply, "Bridge not supported");
#else
      strcpy(reply, "Board not supported");
#endif
    } else if (memcmp(command, "powersaving off", 15) == 0) {
      _prefs->powersaving_enabled = 0;
      savePrefs();
      strcpy(reply, "off");
    } else if (memcmp(command, "powersaving", 11) == 0) {
      if (_prefs->powersaving_enabled) {
        strcpy(reply, "on");
      } else {
        strcpy(reply, "off");
      }
#ifdef DISABLE_PACKET_LOG
    } else if (memcmp(command, "log start", 9) == 0) {
      // the text log file fills InternalFS (28 kB on nRF52) within the hour, and
      // then prefs no longer save; this build has the in-RAM rings instead
      strcpy(reply, "Err - no packet log in this build: rxlog, pktlog, stats-hourly");
#endif
    } else if (memcmp(command, "log start", 9) == 0) {
      _callbacks->setLoggingOn(true);
      strcpy(reply, "   logging on");
    } else if (memcmp(command, "log stop", 8) == 0) {
      _callbacks->setLoggingOn(false);
      strcpy(reply, "   logging off");
    } else if (memcmp(command, "log erase", 9) == 0) {
      _callbacks->eraseLogFile();
      strcpy(reply, "   log erased");
    } else if (sender_timestamp == 0 && memcmp(command, "log", 3) == 0) {
      _callbacks->dumpLogFile();
      strcpy(reply, "   EOF");
    } else if (sender_timestamp == 0 && memcmp(command, "stats-packets", 13) == 0 && (command[13] == 0 || command[13] == ' ')) {
      _callbacks->formatPacketStatsReply(reply);
    } else if (sender_timestamp == 0 && memcmp(command, "stats-radio", 11) == 0 && (command[11] == 0 || command[11] == ' ')) {
      _callbacks->formatRadioStatsReply(reply);
    } else if (sender_timestamp == 0 && memcmp(command, "stats-core", 10) == 0 && (command[10] == 0 || command[10] == ' ')) {
      _callbacks->formatStatsReply(reply);
    } else {
      strcpy(reply, "Unknown command");
    }
}

void CommonCLI::handleSetCmd(uint32_t sender_timestamp, char* command, char* reply) {
  const char* config = &command[4];

  if (memcmp(config, "allow.read.only ", 16) == 0) {
    _prefs->allow_read_only = memcmp(&config[16], "on", 2) == 0;
    savePrefs();
    strcpy(reply, "OK");
  } else if (memcmp(config, "flood.advert.interval ", 22) == 0) {
    int hours = _atoi(&config[22]);
    if ((hours > 0 && hours < 3) || (hours > 168)) {
      strcpy(reply, "Error: interval range is 3-168 hours");
    } else {
      _prefs->flood_advert_interval = (uint8_t)(hours);
      _callbacks->updateFloodAdvertTimer();
      savePrefs();
      strcpy(reply, "OK");
    }
  } else if (memcmp(config, "advert.interval ", 16) == 0) {
    int mins = _atoi(&config[16]);
    if ((mins > 0 && mins < MIN_LOCAL_ADVERT_INTERVAL) || (mins > 240)) {
      sprintf(reply, "Error: interval range is %d-240 minutes", MIN_LOCAL_ADVERT_INTERVAL);
    } else {
      _prefs->advert_interval = (uint8_t)(mins / 2);
      _callbacks->updateAdvertTimer();
      savePrefs();
      strcpy(reply, "OK");
    }
  } else if (memcmp(config, "advert.loc ", 11) == 0) {
    if (memcmp(config+11, "none", 4) == 0) {
      _prefs->advert_loc_policy = ADVERT_LOC_NONE;
      savePrefs();
      strcpy(reply, "OK");
    } else if (memcmp(config+11, "share", 5) == 0) {
      _prefs->advert_loc_policy = ADVERT_LOC_SHARE;
      savePrefs();
      strcpy(reply, "OK");
    } else if (memcmp(config+11, "prefs", 5) == 0) {
      _prefs->advert_loc_policy = ADVERT_LOC_PREFS;
      savePrefs();
      strcpy(reply, "OK");
    } else {
      strcpy(reply, "Error, invalid policy");
    }    
  } else if (memcmp(config, "guest.password ", 15) == 0) {
    char pw[sizeof(_prefs->guest_password)];
    StrHelper::strncpy(pw, &config[15], sizeof(pw));
    if (pw[0] && (strcmp(pw, _prefs->password) == 0 || strcmp(pw, _prefs->ro_password) == 0)) {
      strcpy(reply, "Error, must differ from admin and ro passwords");
    } else {
      strcpy(_prefs->guest_password, pw);
      savePrefs();
      strcpy(reply, "OK");
    }
  } else if (memcmp(config, "ro.password", 11) == 0 && (config[11] == 0 || config[11] == ' ')) {
    char pw[sizeof(_prefs->ro_password)];
    StrHelper::strncpy(pw, config[11] ? &config[12] : "", sizeof(pw));   // no value clears it
    if (pw[0] && (strcmp(pw, _prefs->password) == 0 || strcmp(pw, _prefs->guest_password) == 0)) {
      strcpy(reply, "Error, must differ from admin and guest passwords");
    } else {
      strcpy(_prefs->ro_password, pw);   // blank disables read-only logins
      savePrefs();
      strcpy(reply, "OK");
    }
  } else if (memcmp(config, "prv.key ", 8) == 0) {
    uint8_t prv_key[PRV_KEY_SIZE];
    bool success = mesh::Utils::fromHex(prv_key, PRV_KEY_SIZE, &config[8]);
    // only allow rekey if key is valid
    if (success && mesh::LocalIdentity::validatePrivateKey(prv_key)) {
      mesh::LocalIdentity new_id;
      new_id.readFrom(prv_key, PRV_KEY_SIZE);
      _callbacks->saveIdentity(new_id);
      strcpy(reply, "OK, reboot to apply! New pubkey: ");
      mesh::Utils::toHex(&reply[33], new_id.pub_key, PUB_KEY_SIZE);
    } else {
      strcpy(reply, "Error, bad key");
    }
  } else if (memcmp(config, "name ", 5) == 0) {
    if (isValidName(&config[5])) {
      StrHelper::strncpy(_prefs->node_name, &config[5], sizeof(_prefs->node_name));
      savePrefs();
      _callbacks->onNodeConfigChanged();
      // Přejmenování může vytlačit zapnutou ikonku z advertu, a to je změna,
      // kterou by nikdo neviděl: `set batt.icon` i `get batt.icon` na to
      // upozorňují, ale rename je ta cesta, kterou operátor jde později --
      // a bez tohohle by mu indikátor zmizel ze vzduchu bez jediné hlášky.
      if (_prefs->batt_icon && !mesh::battIconFits(strlen(_prefs->node_name), nameBudget())) {
        sprintf(reply, "OK - ALE jméno má %d B, s ikonkou se vejde jen %d B - batt.icon se zahodí",
                (int)strlen(_prefs->node_name), (int)(nameBudget() - mesh::battIconWidth()));
      } else {
        strcpy(reply, "OK");
      }
    } else {
      strcpy(reply, "Error, bad chars");
    }
  } else if (memcmp(config, "repeat ", 7) == 0) {
    _prefs->disable_fwd = memcmp(&config[7], "off", 3) == 0;
    savePrefs();
    strcpy(reply, _prefs->disable_fwd ? "OK - repeat is now OFF" : "OK - repeat is now ON");
  } else if (memcmp(config, "lat ", 4) == 0) {
    float v;
    if (cli_args::parseFloat(&config[4], -90.0f, 90.0f, &v)) {
      _prefs->node_lat = v;
      _prefs->getGpsPrefs()->applyGuardReference(*_sensors);
      savePrefs();
      _callbacks->onNodeConfigChanged();
      strcpy(reply, "OK");
    } else {
      strcpy(reply, "Error, must be -90..90");
    }
  } else if (memcmp(config, "lon ", 4) == 0) {
    float v;
    if (cli_args::parseFloat(&config[4], -180.0f, 180.0f, &v)) {
      _prefs->node_lon = v;
      _prefs->getGpsPrefs()->applyGuardReference(*_sensors);
      savePrefs();
      _callbacks->onNodeConfigChanged();
      strcpy(reply, "OK");
    } else {
      strcpy(reply, "Error, must be -180..180");
    }
  } else if (memcmp(config, "flood.max.unscoped ", 19) == 0) {
    long m;   // was uint8_t = atoi(): "300" became 44 and passed
    if (cli_args::parseInt(&config[19], 0, 64, &m)) {
      _prefs->flood_max_unscoped = m;
      savePrefs();
      strcpy(reply, "OK");
    } else {
      strcpy(reply, "Error, max 64");
    } 
  } else if (memcmp(config, "flood.max.advert ", 17) == 0) {
    long m;   // was uint8_t = atoi(): "300" became 44 and passed
    if (cli_args::parseInt(&config[17], 0, 64, &m)) {
      _prefs->flood_max_advert = m;
      savePrefs();
      strcpy(reply, "OK");
    } else {
      strcpy(reply, "Error, max 64");
    }
  } else if (memcmp(config, "flood.max ", 10) == 0) {
    long m;   // was uint8_t = atoi(): "300" became 44 and passed
    if (cli_args::parseInt(&config[10], 0, 64, &m)) {
      _prefs->flood_max = m;
      savePrefs();
      strcpy(reply, "OK");
    } else {
      strcpy(reply, "Error, max 64");
    }
  } else if (memcmp(config, "owner.info ", 11) == 0) {
    config += 11;
    char *dp = _prefs->owner_info;
    while (*config && dp - _prefs->owner_info < sizeof(_prefs->owner_info)-1) {
      *dp++ = (*config == '|') ? '\n' : *config;    // translate '|' to newline chars
      config++;
    }
    *dp = 0;
    savePrefs();
    strcpy(reply, "OK");
  } else if (memcmp(config, "loop.detect ", 12) == 0) {
    config += 12;
    uint8_t mode;
    if (memcmp(config, "off", 3) == 0) {
      mode = LOOP_DETECT_OFF;
    } else if (memcmp(config, "minimal", 7) == 0) {
      mode = LOOP_DETECT_MINIMAL;
    } else if (memcmp(config, "moderate", 8) == 0) {
      mode = LOOP_DETECT_MODERATE;
    } else if (memcmp(config, "strict", 6) == 0) {
      mode = LOOP_DETECT_STRICT;
    } else {
      mode = 0xFF;
      strcpy(reply, "Error, must be: off, minimal, moderate, or strict");
    }
    if (mode != 0xFF) {
      _prefs->loop_detect = mode;
      savePrefs();
      strcpy(reply, "OK");
    }
  } else if (sender_timestamp == 0 && memcmp(config, "freq ", 5) == 0) {
    float f;   // was atof(): "abc" saved 0, i.e. 150 MHz after the next boot's clamp
    if (cli_args::parseFloat(&config[5], 150.0f, 2500.0f, &f)) {
      _prefs->freq = f;
      savePrefs();
      strcpy(reply, "OK - reboot to apply");
    } else {
      strcpy(reply, "Error, must be 150-2500 MHz");
    }
#ifdef WITH_BRIDGE
  } else if (memcmp(config, "bridge.enabled ", 15) == 0) {
    _prefs->bridge_enabled = memcmp(&config[15], "on", 2) == 0;
    _callbacks->setBridgeState(_prefs->bridge_enabled);
    savePrefs();
    strcpy(reply, "OK");
  } else if (memcmp(config, "bridge.delay ", 13) == 0) {
    int delay = _atoi(&config[13]);
    if (delay >= 0 && delay <= 10000) {
      _prefs->bridge_delay = (uint16_t)delay;
      savePrefs();
      strcpy(reply, "OK");
    } else {
      strcpy(reply, "Error: delay must be between 0-10000 ms");
    }
  } else if (memcmp(config, "bridge.source ", 14) == 0) {
    _prefs->bridge_pkt_src = memcmp(&config[14], "rx", 2) == 0;
    savePrefs();
    strcpy(reply, "OK");
#endif
#ifdef WITH_RS232_BRIDGE
  } else if (memcmp(config, "bridge.baud ", 12) == 0) {
    uint32_t baud = atoi(&config[12]);
    if (baud >= 9600 && baud <= BRIDGE_MAX_BAUD) {
      _prefs->bridge_baud = (uint32_t)baud;
      _callbacks->restartBridge();
      savePrefs();
      strcpy(reply, "OK");
    } else {
      sprintf(reply, "Error: baud rate must be between 9600-%d",BRIDGE_MAX_BAUD);
    }
#endif
#if defined(WITH_ESPNOW_BRIDGE) || defined(WITH_NRF52_WIRELESS_BRIDGE)
  } else if (memcmp(config, "bridge.channel ", 15) == 0) {
    char* end;
    long ch = strtol(&config[15], &end, 10);
#ifdef WITH_NRF52_WIRELESS_BRIDGE
    const int max_ch = NRF52RadioBridge::NUM_CHANNELS;
#else
    const int max_ch = 14;
#endif
    if (end != &config[15] && *end == 0 && ch > 0 && ch <= max_ch) {
      _prefs->bridge_channel = (uint8_t)ch;
      _callbacks->restartBridge();
      savePrefs();
      strcpy(reply, "OK");
    } else {
      sprintf(reply, "Error: channel must be between 1-%d", max_ch);
    }
  } else if (memcmp(config, "bridge.secret ", 14) == 0) {
    StrHelper::strncpy(_prefs->bridge_secret, &config[14], sizeof(_prefs->bridge_secret));
    _callbacks->restartBridge();
    savePrefs();
    strcpy(reply, "OK");
#endif
#ifdef WITH_NRF52_WIRELESS_BRIDGE
  } else if (memcmp(config, "bridge.txpower ", 15) == 0) {
    char* end;
    long dbm = strtol(&config[15], &end, 10);
    if (end != &config[15] && *end == 0 && dbm >= NRF52RadioBridge::MIN_TX_POWER &&
        dbm <= NRF52RadioBridge::MAX_TX_POWER) {
      _prefs->bridge_tx_power = (int8_t)dbm;
      _callbacks->restartBridge();
      savePrefs();
      sprintf(reply, "OK - %d dBm", NRF52RadioBridge::supportedTxPower(_prefs->bridge_tx_power));
    } else {
      sprintf(reply, "Error: tx power must be between %d and %d dBm", NRF52RadioBridge::MIN_TX_POWER,
              NRF52RadioBridge::MAX_TX_POWER);
    }
#endif
  } else if (memcmp(config, "batt.icon.lo ", 13) == 0 || memcmp(config, "batt.icon.hi ", 13) == 0) {
    bool is_lo = config[10] == 'l';
    int mv = atoi(&config[13]);
    if (mv != 0 && (mv < 2500 || mv > 4500)) {
      strcpy(reply, "Error: expected 2500..4500, or 0 for default");
    } else {
      if (is_lo) _prefs->batt_icon_lo = mv; else _prefs->batt_icon_hi = mv;
      savePrefs();
      uint16_t lo = _prefs->batt_icon_lo ? _prefs->batt_icon_lo : BATT_ICON_LO_MV;
      uint16_t hi = _prefs->batt_icon_hi ? _prefs->batt_icon_hi : BATT_ICON_HI_MV;
      if (hi <= lo) {
        strcpy(reply, "OK - WARNING: hi <= lo, level will stay at 0");
      } else {
        sprintf(reply, "OK - scale %d..%d mV, %d levels, step %d mV",
                (uint32_t)lo, (uint32_t)hi, (uint32_t)mesh::battIconLevels(),
                (uint32_t)((hi - lo) / mesh::battIconLevels()));
      }
    }
  } else if (memcmp(config, "batt.icon ", 10) == 0) {
    _prefs->batt_icon = memcmp(&config[10], "on", 2) == 0 ? 1 : 0;
    savePrefs();
    if (!_prefs->batt_icon) {
      strcpy(reply, "off");
    } else if (!mesh::battIconFits(strlen(_prefs->node_name), nameBudget())) {
      // Say so now rather than let the operator wonder why nothing shows up:
      // the icon is dropped whole when it doesn't fit.
      sprintf(reply, "on - BUT name is %d B, max %d B with icon - icon omitted",
              (int)strlen(_prefs->node_name),
              (int)(nameBudget() - mesh::battIconWidth()));
    } else {
      strcpy(reply, "on - shows on next advert");
    }
  } else if (memcmp(config, "adc.multiplier ", 15) == 0) {
    float m;
    if (!cli_args::parseFloat(&config[15], 0.0f, 10.0f, &m)) {
      strcpy(reply, "Error, must be 0-10 (0 = board default)");
      return;
    }
    _prefs->adc_multiplier = m;
    if (_board->setAdcMultiplier(_prefs->adc_multiplier)) {
      savePrefs();
      if (_prefs->adc_multiplier == 0.0f) {
        strcpy(reply, "OK - using default board multiplier");
      } else {
        sprintf(reply, "OK - multiplier set to %.3f", _prefs->adc_multiplier);
      }
    } else {
      _prefs->adc_multiplier = 0.0f;
      strcpy(reply, "Error: unsupported");
    };
  #if defined(USE_LR2021)
  } else if (memcmp(config, "extra.sf ", 9) == 0) {
    StrHelper::strncpy(tmp, &config[9], sizeof(tmp));
    const char *parts[4];
    uint8_t sideDetSFs[4];
    int num = mesh::Utils::parseTextParts(tmp, parts, 4);
    if (num > 3) {
      sprintf(reply, "Invalid extra SF config");
    } else {
      for (int i = 0; i < num; i++) {
        sideDetSFs[i] = atoi(parts[i]);
      }
      sideDetSFs[num] = 0;
      if (_callbacks->configSideDetectors(sideDetSFs, num, _prefs->bw)) {
        for (int i = 0; i <= num; i++) _prefs->extra_sf[i] = sideDetSFs[i];
        savePrefs();
        sprintf(reply, "OK - extra SFs set");
      } else {
        sprintf(reply, "Invalid extra SF config");
      }
    }
  #endif
  } else {
    strcpy(reply, "unknown config: ");
    StrHelper::strncpy(&reply[16], config, 160-17);
  }
}

void CommonCLI::handleGetCmd(uint32_t sender_timestamp, char* command, char* reply) {
  const char* config = &command[4];
#ifdef LOCKED_NODE
  // CUSTOM (TeTeHacko): a locked node gives its secrets to nobody -- not to the
  // USB console (no login: whoever holds the board), not to the BLE console, not
  // to an admin over the mesh. docs/locked-bootloader.md, point 4.
  if (memcmp(config, "prv.key", 7) == 0 || memcmp(config, "guest.password", 14) == 0 ||
      memcmp(config, "bridge.secret", 13) == 0) {
    strcpy(reply, "Error: locked build");
    return;
  }
#endif
#if defined(NRF52_PLATFORM)
  // CUSTOM (TeTeHacko): which silicon, and whether SWD can read the flash
  // (docs/locked-bootloader.md, point 5). Variant xxF0 and later = rev3, where
  // the hardware closes the debug port unless the firmware opens it on every
  // boot -- ours never does; rev1/rev2 obey UICR.APPROTECT alone (0xFF = open).
  if (memcmp(config, "chip", 4) == 0 && config[4] == 0) {
    uint32_t v = NRF_FICR->INFO.VARIANT;
    uint32_t ap = NRF_UICR->APPROTECT;
    sprintf(reply, "> nRF%lx %c%c%c%c, uicr.approtect %08lx (%s)", (unsigned long)NRF_FICR->INFO.PART,
            (char)(v >> 24), (char)(v >> 16), (char)(v >> 8), (char)v, (unsigned long)ap,
            (ap & 0xFF) == 0xFF ? "open" : "protected");
    return;
  }
#endif
  if (memcmp(config, "allow.read.only", 15) == 0) {
    sprintf(reply, "> %s", _prefs->allow_read_only ? "on" : "off");
  } else if (memcmp(config, "flood.advert.interval", 21) == 0) {
    sprintf(reply, "> %d", ((uint32_t) _prefs->flood_advert_interval));
  } else if (memcmp(config, "advert.interval", 15) == 0) {
    sprintf(reply, "> %d", ((uint32_t) _prefs->advert_interval) * 2);
  } else if (memcmp(config, "advert.loc", 10) == 0) {
    switch (_prefs->advert_loc_policy) {
      case ADVERT_LOC_NONE:
        strcpy(reply, "> none");
        break;
      case ADVERT_LOC_PREFS:
        strcpy(reply, "> prefs");
        break;
      case ADVERT_LOC_SHARE:
        strcpy(reply, "> share");
        break;
      default:
        strcpy(reply, "Error, invalid policy");
    }    
  } else if (memcmp(config, "guest.password", 14) == 0) {
    sprintf(reply, "> %s", _prefs->guest_password);
  } else if (memcmp(config, "ro.password", 11) == 0) {
    sprintf(reply, "> %s", _prefs->ro_password);
  } else if (sender_timestamp == 0 && memcmp(config, "prv.key", 7) == 0) {  // from serial command line only
    uint8_t prv_key[PRV_KEY_SIZE];
    int len = _callbacks->getSelfId().writeTo(prv_key, PRV_KEY_SIZE);
    mesh::Utils::toHex(tmp, prv_key, len);
    sprintf(reply, "> %s", tmp);
  } else if (memcmp(config, "batt.icon.lo", 12) == 0) {
    sprintf(reply, "> %d", (uint32_t)(_prefs->batt_icon_lo ? _prefs->batt_icon_lo : BATT_ICON_LO_MV));
  } else if (memcmp(config, "batt.icon.hi", 12) == 0) {
    sprintf(reply, "> %d", (uint32_t)(_prefs->batt_icon_hi ? _prefs->batt_icon_hi : BATT_ICON_HI_MV));
  } else if (memcmp(config, "batt.icon", 9) == 0) {
    // Report what actually goes on the air, not just the flag: the indicator
    // is dropped when the name leaves no room, and the voltage is the only way
    // to tell "not there yet" from "board reads nothing".
    if (!_prefs->batt_icon) {
      strcpy(reply, "> off");
    } else if (!mesh::battIconFits(strlen(_prefs->node_name), nameBudget())) {
      strcpy(reply, "> on (omitted, name too long)");
    } else if (_board->isExternalPowered()) {
      strcpy(reply, "> on (external power)");
    } else {
      uint16_t mv = _board->getBattMilliVolts();
      if (mv == 0) {
        strcpy(reply, "> on (omitted, no battery reading)");
      } else {
        // What the NEXT advert would carry, not what the last one did: the
        // state only advances in advertName(), so reporting the stored level
        // had `get` disagreeing with the advert that went out moments later.
        // Predicting is read-only -- _batt_level is deliberately not updated.
        uint16_t lo = _prefs->batt_icon_lo ? _prefs->batt_icon_lo : BATT_ICON_LO_MV;
        uint16_t hi = _prefs->batt_icon_hi ? _prefs->batt_icon_hi : BATT_ICON_HI_MV;
        uint8_t n = mesh::battIconLevels();
        uint8_t next = mesh::battIconLevel(_batt_level, mv, lo, hi, n, BATT_ICON_HYST_MV);
        sprintf(reply, "> on (level %d/%d, %d mV, scale %d..%d)",
                (uint32_t)(next + 1), (uint32_t)n, (uint32_t)mv, (uint32_t)lo, (uint32_t)hi);
      }
    }
  } else if (memcmp(config, "name", 4) == 0) {
    sprintf(reply, "> %s", _prefs->node_name);
  } else if (memcmp(config, "repeat", 6) == 0) {
    sprintf(reply, "> %s", _prefs->disable_fwd ? "off" : "on");
  } else if (memcmp(config, "lat", 3) == 0) {
    sprintf(reply, "> %s", StrHelper::ftoa(_prefs->node_lat));
  } else if (memcmp(config, "lon", 3) == 0) {
    sprintf(reply, "> %s", StrHelper::ftoa(_prefs->node_lon));
  } else if (memcmp(config, "flood.max.advert", 16) == 0) {
    sprintf(reply, "> %d", (uint32_t)_prefs->flood_max_advert);
  } else if (memcmp(config, "flood.max.unscoped", 18) == 0) {
    sprintf(reply, "> %d", (uint32_t)_prefs->flood_max_unscoped);
  } else if (memcmp(config, "flood.max", 9) == 0) {
    sprintf(reply, "> %d", (uint32_t)_prefs->flood_max);
  } else if (memcmp(config, "owner.info", 10) == 0) {
    auto start = reply;
    *reply++ = '>';
    *reply++ = ' ';
    const char* sp = _prefs->owner_info;
    while (*sp && reply - start < 159) {
      *reply++ = (*sp == '\n') ? '|' : *sp;    // translate newline back to orig '|'
      sp++;
    }
    *reply = 0;  // set null terminator
  } else if (memcmp(config, "loop.detect", 11) == 0) {
    if (_prefs->loop_detect == LOOP_DETECT_OFF) {
      strcpy(reply, "> off");
    } else if (_prefs->loop_detect == LOOP_DETECT_MINIMAL) {
      strcpy(reply, "> minimal");
    } else if (_prefs->loop_detect == LOOP_DETECT_MODERATE) {
      strcpy(reply, "> moderate");
    } else {
      strcpy(reply, "> strict");
    }
  } else if (memcmp(config, "public.key", 10) == 0) {
    strcpy(reply, "> ");
    mesh::Utils::toHex(&reply[2], _callbacks->getSelfId().pub_key, PUB_KEY_SIZE);
  } else if (memcmp(config, "role", 4) == 0) {
    sprintf(reply, "> %s", _callbacks->getRole());
  } else if (memcmp(config, "bridge.type", 11) == 0) {
    sprintf(reply, "> %s",
#ifdef WITH_RS232_BRIDGE
            "rs232"
#elif WITH_ESPNOW_BRIDGE
            "espnow"
#elif WITH_NRF52_WIRELESS_BRIDGE
            "nrf52-wireless"
#else
            "none"
#endif
    );
#ifdef WITH_BRIDGE
  } else if (memcmp(config, "bridge.enabled", 14) == 0) {
    sprintf(reply, "> %s", _prefs->bridge_enabled ? "on" : "off");
  } else if (memcmp(config, "bridge.delay", 12) == 0) {
    sprintf(reply, "> %d", (uint32_t)_prefs->bridge_delay);
  } else if (memcmp(config, "bridge.source", 13) == 0) {
    sprintf(reply, "> %s", _prefs->bridge_pkt_src ? "logRx" : "logTx");
#endif
#ifdef WITH_RS232_BRIDGE
  } else if (memcmp(config, "bridge.baud", 11) == 0) {
    sprintf(reply, "> %d", (uint32_t)_prefs->bridge_baud);
#endif
#if defined(WITH_ESPNOW_BRIDGE) || defined(WITH_NRF52_WIRELESS_BRIDGE)
  } else if (memcmp(config, "bridge.channel", 14) == 0) {
    sprintf(reply, "> %d", (uint32_t)_prefs->bridge_channel);
  } else if (memcmp(config, "bridge.secret", 13) == 0) {
    sprintf(reply, "> %s", _prefs->bridge_secret);
#endif
#ifdef WITH_NRF52_WIRELESS_BRIDGE
  } else if (memcmp(config, "bridge.txpower", 14) == 0) {
    sprintf(reply, "> %d", (int)NRF52RadioBridge::supportedTxPower(_prefs->bridge_tx_power));
#endif
  } else if (memcmp(config, "bootloader.ver", 14) == 0) {
  #ifdef NRF52_PLATFORM
      char ver[32];
      if (_board->getBootloaderVersion(ver, sizeof(ver))) {
          sprintf(reply, "> %s", ver);
      } else {
          strcpy(reply, "> unknown");
      }
  #else
      strcpy(reply, "Error: unsupported");
  #endif
  } else if (memcmp(config, "adc.multiplier", 14) == 0) {
    float adc_mult = _board->getAdcMultiplier();
    if (adc_mult == 0.0f) {
      strcpy(reply, "Error: unsupported");
    } else {
      sprintf(reply, "> %.3f", adc_mult);
    }
  // Power management commands
  } else if (memcmp(config, "pwrmgt.support", 14) == 0) {
#ifdef NRF52_POWER_MANAGEMENT
    strcpy(reply, "> supported");
#else
    strcpy(reply, "> unsupported");
#endif
  } else if (memcmp(config, "pwrmgt.source", 13) == 0) {
#ifdef NRF52_POWER_MANAGEMENT
    strcpy(reply, _board->isExternalPowered() ? "> external" : "> battery");
#else
    strcpy(reply, "ERROR: Power management not supported");
#endif
  } else if (memcmp(config, "pwrmgt.bootreason", 17) == 0) {
    sprintf(reply, "> Reset: %s; Shutdown: %s",
      _board->getResetReasonString(_board->getResetReason()),
      _board->getShutdownReasonString(_board->getShutdownReason()));
  } else if (memcmp(config, "pwrmgt.bootmv", 13) == 0) {
#ifdef NRF52_POWER_MANAGEMENT
    sprintf(reply, "> %u mV", _board->getBootVoltage());
#else
    strcpy(reply, "ERROR: Power management not supported");
#endif
  } else if (memcmp(config, "extra.sf", 8) == 0) {
    char* tmp = reply;
    for (int i = 0; i < 3 && _prefs->extra_sf[i] != 0; i++) {
      tmp += sprintf(tmp, "%s%d", (i == 0) ? "" : ",", _prefs->extra_sf[i]);
    } 
    if (tmp == reply) {
      sprintf(reply, "No extra SF configured");
    }
  } else {
    // CUSTOM (TeTeHacko): bounded echo, as the `set` branch does. An unbounded
    // sprintf put a remote `get <167 chars>` (172 B reply) into the 164 B the
    // repeater and room server leave for it (temp[169] minus the 5 B header).
    strcpy(reply, "??: ");
    StrHelper::strncpy(&reply[4], config, 160-5);
  }
}

static char* skipSpaces(char* s) {
  while (*s == ' ') s++;
  return s;
}

static void rtrimSpaces(char* s) {
  char* e = s + strlen(s);
  while (e > s && e[-1] == ' ') *--e = '\0';
}

static char* takeToken(char** cursor) {
  char* p = skipSpaces(*cursor);
  if (*p == '\0') { *cursor = p; return nullptr; }
  char* tok = p;
  while (*p && *p != ' ') p++;
  if (*p) *p++ = '\0';
  *cursor = p;
  return tok;
}

static char* splitNameJump(char* tok) {
  for (char* q = tok; *q; q++) {
    if (*q == '|' || *q == ',') {
      *q = '\0';
      char* jump = skipSpaces(q + 1);
      rtrimSpaces(jump);
      return jump;
    }
  }
  return nullptr;
}

static bool processRegionDefSegment(RegionMap* map, char* tok, RegionEntry** cursor, char* reply) {
  char* jump = splitNameJump(tok);
  char* name = skipSpaces(tok);
  if (*name == '\0') { snprintf(reply, 160, "Err - empty name"); return false; }
  if (jump && *jump == '\0') { snprintf(reply, 160, "Err - empty jump"); return false; }

  RegionEntry* r = map->putRegion(name, (*cursor)->id);
  if (r == NULL) { snprintf(reply, 160, "Err - put failed: %s", name); return false; }
  r->flags = 0;

  if (jump) {
    RegionEntry* j = map->findByNamePrefix(jump);
    if (j == NULL) { snprintf(reply, 160, "Err - unknown jump: %s", jump); return false; }
    *cursor = j;
  } else {
    *cursor = r;
  }
  return true;
}

void CommonCLI::handleRegionCmd(char* command, char* reply) {
  reply[0] = 0;

  // `region def`: must run before parseTextParts mutates the buffer
  char* cmd = skipSpaces(command);
  if (strncmp(cmd, "region def", 10) == 0 && (cmd[10] == ' ' || cmd[10] == '\0')) {
    char* payload = skipSpaces(cmd + 10);
    rtrimSpaces(payload);
    if (*payload == '\0') { snprintf(reply, 160, "Err - empty def"); return; }

    RegionEntry* cursor = &_region_map->getWildcard();
    for (char* tok; (tok = takeToken(&payload)) != nullptr; ) {
      if (!processRegionDefSegment(_region_map, tok, &cursor, reply)) return;
    }
    _region_map->exportTo(reply, 160);
    return;
  }

  const char* parts[4];
  int n = mesh::Utils::parseTextParts(command, parts, 4, ' ');
  if (n == 1) {
    _region_map->exportTo(reply, 160);
  } else if (n >= 2 && strcmp(parts[1], "load") == 0) {
    _callbacks->startRegionsLoad();
  } else if (n >= 2 && strcmp(parts[1], "save") == 0) {
    _prefs->discovery_mod_timestamp = getRTCClock()->getCurrentTime();   // this node is now 'modified' (for discovery info)
    savePrefs();
    bool success = _callbacks->saveRegions();
    strcpy(reply, success ? "OK" : "Err - save failed");
  } else if (n >= 3 && strcmp(parts[1], "allowf") == 0) {
    auto region = _region_map->findByNamePrefix(parts[2]);
    if (region) {
      region->flags &= ~REGION_DENY_FLOOD;
      strcpy(reply, "OK");
    } else {
      strcpy(reply, "Err - unknown region");
    }
  } else if (n >= 3 && strcmp(parts[1], "denyf") == 0) {
    auto region = _region_map->findByNamePrefix(parts[2]);
    if (region) {
      region->flags |= REGION_DENY_FLOOD;
      strcpy(reply, "OK");
    } else {
      strcpy(reply, "Err - unknown region");
    }
  } else if (n >= 3 && strcmp(parts[1], "get") == 0) {
    auto region = _region_map->findByNamePrefix(parts[2]);
    if (region) {
      auto parent = _region_map->findById(region->parent);
      if (parent && parent->id != 0) {
        sprintf(reply, " %s (%s) %s", region->name, parent->name, (region->flags & REGION_DENY_FLOOD) ? "" : "F");
      } else {
        sprintf(reply, " %s %s", region->name, (region->flags & REGION_DENY_FLOOD) ? "" : "F");
      }
    } else {
      strcpy(reply, "Err - unknown region");
    }
  } else if (n >= 3 && strcmp(parts[1], "home") == 0) {
    auto home = _region_map->findByNamePrefix(parts[2]);
    if (home) {
      _region_map->setHomeRegion(home);
      sprintf(reply, " home is now %s", home->name);
    } else {
      strcpy(reply, "Err - unknown region");
    }
  } else if (n == 2 && strcmp(parts[1], "home") == 0) {
    auto home = _region_map->getHomeRegion();
    sprintf(reply, " home is %s", home ? home->name : "*");
  } else if (n >= 3 && strcmp(parts[1], "default") == 0) {
    if (strcmp(parts[2], "<null>") == 0) {
      _region_map->setDefaultRegion(NULL);
      _callbacks->onDefaultRegionChanged(NULL);
      if (!_callbacks->saveRegions()) saveFailed();  // persist in one atomic step
      sprintf(reply, " default scope is now <null>");
    } else {
      auto def = _region_map->findByNamePrefix(parts[2]);
      if (def == NULL) {
        def = _region_map->putRegion(parts[2], 0);  // auto-create the default region
      }
      if (def) {
        def->flags = 0;   // make sure allow flood enabled
        _region_map->setDefaultRegion(def);
        _callbacks->onDefaultRegionChanged(def);
        if (!_callbacks->saveRegions()) saveFailed();  // persist in one atomic step
        sprintf(reply, " default scope is now %s", def->name);
      } else {
        strcpy(reply, "Err - region table full");
      }
    }
  } else if (n == 2 && strcmp(parts[1], "default") == 0) {
    auto def = _region_map->getDefaultRegion();
    sprintf(reply, " default scope is %s", def ? def->name : "<null>");
  } else if (n >= 3 && strcmp(parts[1], "put") == 0) {
    auto parent = n >= 4 ? _region_map->findByNamePrefix(parts[3]) : &(_region_map->getWildcard());
    if (parent == NULL) {
      strcpy(reply, "Err - unknown parent");
    } else {
      auto region = _region_map->putRegion(parts[2], parent->id);
      if (region == NULL) {
        strcpy(reply, "Err - unable to put");
      } else {
        region->flags = 0;   // New default: enable flood
        strcpy(reply, "OK - (flood allowed)");
      }
    }
  } else if (n >= 3 && strcmp(parts[1], "remove") == 0) {
    auto region = _region_map->findByName(parts[2]);
    if (region) {
      if (_region_map->removeRegion(*region)) {
        strcpy(reply, "OK");
      } else {
        strcpy(reply, "Err - not empty");
      }
    } else {
      strcpy(reply, "Err - not found");
    }
  } else if (n >= 3 && strcmp(parts[1], "list") == 0) {
    uint8_t mask = 0;
    bool invert = false;
    
    if (strcmp(parts[2], "allowed") == 0) {
      mask = REGION_DENY_FLOOD;
      invert = false;  // list regions that DON'T have DENY flag
    } else if (strcmp(parts[2], "denied") == 0) {
      mask = REGION_DENY_FLOOD;
      invert = true;   // list regions that DO have DENY flag
    } else {
      strcpy(reply, "Err - use 'allowed' or 'denied'");
      return;
    }
    
    int len = _region_map->exportNamesTo(reply, 160, mask, invert);
    if (len == 0) {
      strcpy(reply, "-none-");
    }
  } else {
    strcpy(reply, "Err - ??");
  }
}
