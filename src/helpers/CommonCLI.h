#pragma once

#include "Mesh.h"
#include <helpers/IdentityStore.h>
#include <helpers/SensorManager.h>
#include <helpers/ClientACL.h>
#include <helpers/RegionMap.h>
#include <helpers/ConfigSerializer.h>
#include <helpers/CommonRadioPrefs.h>
#include <helpers/CommonGpsPrefs.h>
#include <helpers/DynamicConfigSerializer.h>

#if defined(WITH_RS232_BRIDGE) || defined(WITH_ESPNOW_BRIDGE) || defined(WITH_NRF52_WIRELESS_BRIDGE)
#define WITH_BRIDGE
#endif

#define ADVERT_LOC_NONE       0
#define ADVERT_LOC_SHARE      1
#define ADVERT_LOC_PREFS      2

#define LOOP_DETECT_OFF       0
#define LOOP_DETECT_MINIMAL   1
#define LOOP_DETECT_MODERATE  2
#define LOOP_DETECT_STRICT    3

class NodePrefs : public ConfigSerializer {
public:
  // in-memory backing data
  float airtime_factor = 0;
  char node_name[32];
  double node_lat = 0, node_lon = 0;
  char password[16];
  float freq = 0;
  int8_t tx_power_dbm = 0;
  uint8_t disable_fwd = 0;
  uint8_t advert_interval = 0;       // minutes / 2
  uint8_t flood_advert_interval = 0; // hours
  float rx_delay_base = 0;
  float tx_delay_factor = 0;
  char guest_password[16];
  char ro_password[16];
  float direct_tx_delay_factor = 0;
  uint32_t guard;
  uint8_t sf = 0;
  uint8_t cr = 0;
  uint8_t allow_read_only = 0;
  uint8_t multi_acks = 0;
  float bw = 0;
  uint8_t flood_max = 0;
  uint8_t flood_max_unscoped = 0;
  uint8_t flood_max_advert = 0;
  uint8_t interference_threshold = 0;
  uint8_t agc_reset_interval = 0; // secs / 4
  // Bridge settings
  uint8_t bridge_enabled = 0; // boolean
  uint16_t bridge_delay = 0;  // milliseconds (default 500 ms)
  uint8_t bridge_pkt_src = 0; // 0 = logTx, 1 = logRx (default logTx)
  uint32_t bridge_baud = 0;   // 9600, 19200, 38400, 57600, 115200 (default 115200)
  uint8_t bridge_channel = 0; // 1-14 (ESP-NOW only)
  char bridge_secret[16]; // for XOR encryption of bridge packets (ESP-NOW only)
  int8_t bridge_tx_power = 0; // dBm (nRF52 2.4GHz bridge only)
  // Power setting
  uint8_t powersaving_enabled = 0; // boolean
  // Gps settings
  uint8_t gps_enabled = 0;
  uint32_t gps_interval = 0; // in seconds
  uint32_t gps_period = 0; // periodic acquisition interval in seconds
  int32_t gps_fence = -1;   // GPS_GUARD fence in metres, 0 = off, -1 = build default
  int32_t gps_first_fix = -1; // first-fix timeout in seconds, 0 = no limit, -1 = build default
  uint8_t gps_guard = 1;    // GPS_GUARD on/off
  uint8_t advert_loc_policy = 0;
  uint32_t discovery_mod_timestamp = 0;
  float adc_multiplier = 0;
  float ina_shunt_mohm = 0;   // CUSTOM (TeTeHacko): INA shunt in mOhm, 0 = build default
  uint8_t ina_coulomb = 0;    // CUSTOM (TeTeHacko): INA226 as the battery charge counter
  char owner_info[120];
  uint8_t rx_boosted_gain = 0; // power settings
#ifdef WITH_RX_POWERSAVING
  RxPowerSavingConfig rxps;     // CUSTOM (TeTeHacko): RX duty cycle, off by default
#endif
  uint8_t radio_fem_rxgain = 0; // LoRa FEM RX gain setting
  uint8_t radio_fem_txgain = 0; // LoRa FEM TX gain setting
  uint8_t path_hash_mode = 0;   // which path mode to use when sending
  uint8_t loop_detect = 0;
  uint8_t cad_enabled = 0;      // hardware Channel Activity Detection before TX (boolean)
  uint8_t extra_sf[4];
  // CUSTOM (TeTeHacko): antispam knobs of simple_repeater. Live here so that the
  // existing savePrefs()/loadPrefs() machinery persists them; other examples
  // just leave them at defaults.
  uint8_t fairness_enabled = 0;  // FairnessLimiter runtime kill switch
  char filter_deny[128];         // channel-filter deny list, comma-separated node names
  // channel hashes (payload[0] of GRP_TXT/GRP_DATA) this node refuses to forward,
  // keyless -- works on private channels too. See ChannelFilter.h (`filter hash`).
  uint8_t deny_hash[8];
  uint8_t deny_hash_n = 0;
  uint16_t deny_hash_secs[8];      // per entry: 0 = block, else pass one per N s (throttle)
  // relays whose floods this node refuses to re-air: pubkey prefixes of 2..4
  // bytes, matched against the hop hashes of the path (`filter path`).
  uint8_t deny_path[8][4];
  uint8_t deny_path_len[8];        // significant bytes per row, 0 = unused
  uint8_t deny_path_n = 0;
  // `filter flow` rules, one packed FLOW_REC_LEN (22) byte record per entry, all
  // zero = unused (FlowRules.h flowPack). One key per record: the config reader
  // holds a token of at most 63 bytes. The legacy deny_hash/deny_path above are
  // only read, to migrate once at boot (examples/simple_repeater/ChannelFilter.h).
  uint8_t flow_rec[24][22];
  uint16_t filter_age_min = 0;     // drop decrypted group texts older than this; 0 = off
  uint8_t filter_dry_run = 0;      // count `filter` verdicts, forward anyway
  // Battery state as an icon on the advertised name (see BatteryIcon.h).
  // Off by default: it costs bytes of the name, so it has to be asked for.
  uint8_t batt_icon = 0;         // boolean
  uint16_t batt_icon_lo = 0;     // scale bottom in mV; 0 = BATT_ICON_LO_MV
  uint16_t batt_icon_hi = 0;     // scale top in mV;    0 = BATT_ICON_HI_MV
  // FairnessLimiter runtime tuning; 0 = use the firmware build default.
  uint8_t fair_group_cap = 0, fair_sender_cap = 0, fair_advert_cap = 0;
  uint16_t fair_group_refill_s = 0, fair_sender_refill_s = 0, fair_advert_refill_s = 0;
  uint16_t fair_advert_hours = 0;  // per-origin advert window, hours; 0 = off
  uint8_t fair_dry_run = 0;        // count FairnessLimiter verdicts, forward anyway
  // Radio silence watchdog (RadioSilenceWatchdog.h, simple_repeater): minutes
  // without a received frame before the receiver is re-armed, then rebooted; 0 = off.
  uint16_t radio_silence_min = 0;

private:
  class RadioPrefs : public CommonRadioPrefs {
    NodePrefs* _parent;
  protected:
    void structure() override {
      def("freq", _parent->freq);
      def("bw", _parent->bw);
      def("sf", _parent->sf);
      def("cr", _parent->cr);
      def("cad", _parent->cad_enabled);
      def("int_thr", _parent->interference_threshold);
      def("rxgain", _parent->rx_boosted_gain);
      def("fem_rxgain", _parent->radio_fem_rxgain);
      def("fem_txgain", _parent->radio_fem_txgain);
      def("tx", _parent->tx_power_dbm);
      def("af", _parent->airtime_factor);
      def("rxdelay", _parent->rx_delay_base);
      def("f_txdelay", _parent->tx_delay_factor);
      def("d_txdelay", _parent->direct_tx_delay_factor);
      def("agc_int", _parent->agc_reset_interval);
      def("hash_mode", _parent->path_hash_mode);
      def("multi_ack", _parent->multi_acks);
#ifdef WITH_RX_POWERSAVING
      def("rxps_en", _parent->rxps.enabled);
      def("rxps_rx_us", _parent->rxps.rx_us);
      def("rxps_sleep_us", _parent->rxps.sleep_us);
      def("rxps_level", _parent->rxps.level);
      def("rxps_preamble", _parent->rxps.preamble);
#endif
      def("rsilence", _parent->radio_silence_min);
    }
  public:
    RadioPrefs(NodePrefs* parent) : _parent(parent) { }
#ifdef WITH_RX_POWERSAVING
    RxPowerSavingConfig* getRxPowerSavingConfig() override { return &_parent->rxps; }
#endif
    // CommonRadioPrefs interface
    float getFreq() const override { return _parent->freq; }
    void setFreq(float f) override { _parent->freq = f; markDirty(); }
    float getBandwidth() const override { return _parent->bw; }
    void setBandwidth(float bw) override { _parent->bw = bw; markDirty(); }
    uint8_t getSpreadFactor() const override { return _parent->sf; }
    void setSpreadFactor(uint8_t sf) override { _parent->sf = sf; markDirty(); }
    uint8_t getCodingRate() const override { return _parent->cr; }
    void setCodingRate(uint8_t cr) override { _parent->cr = cr; markDirty(); }
    float getAirtimeFactor() const override { return _parent->airtime_factor; }
    void setAirtimeFactor(float af) override { _parent->airtime_factor = af; markDirty(); }
    bool isCadEnabled() const override { return _parent->cad_enabled; }
    void setCadEnabled(bool en) override { _parent->cad_enabled = en; markDirty(); }
    uint8_t getIntThresh() const override { return _parent->interference_threshold; }
    void setIntThresh(uint8_t t) override { _parent->interference_threshold = t; markDirty(); }
    uint8_t getRxGain() const override { return _parent->rx_boosted_gain; }
    void setRxGain(uint8_t g) override { _parent->rx_boosted_gain = g; markDirty(); }
    int8_t getTxPower() const override { return _parent->tx_power_dbm; }
    void setTxPower(int8_t dbm) override { _parent->tx_power_dbm = dbm; markDirty(); }
    float getRxDelay() const override { return _parent->rx_delay_base; }
    void setRxDelay(float d) override { _parent->rx_delay_base = d; markDirty(); }
    uint16_t getAgcResetInt() const override { return _parent->agc_reset_interval * 4; }
    void setAgcResetInt(uint16_t secs) override { _parent->agc_reset_interval = secs / 4; markDirty(); }
    uint8_t getHashMode() const override { return _parent->path_hash_mode; }
    void setHashMode(uint8_t m) override { _parent->path_hash_mode = m; markDirty(); }
    uint8_t getMultiAcks() const override { return _parent->multi_acks; }
    void setMultiAcks(uint8_t m) override { _parent->multi_acks = m; markDirty(); }
    float getFloodTxDelay() const override { return _parent->tx_delay_factor; }
    void setFloodTxDelay(float d) override { _parent->tx_delay_factor = d; markDirty(); }
    float getDirectTxDelay() const override { return _parent->direct_tx_delay_factor; }
    void setDirectTxDelay(float d) override { _parent->direct_tx_delay_factor = d; markDirty(); }
    uint8_t getFEMRxGain() const override { return _parent->radio_fem_rxgain; }
    void setFEMRxGain(uint8_t g) override { _parent->radio_fem_rxgain = g; markDirty(); }
    uint8_t getFEMTxGain() const override { return _parent->radio_fem_txgain; }
    void setFEMTxGain(uint8_t g) override { _parent->radio_fem_txgain = g; markDirty(); }
  };
  RadioPrefs radio;

  class BridgePrefs : public ConfigSerializer {
    NodePrefs* _parent;
  protected:
    void structure() override {
      def("en", _parent->bridge_enabled); // boolean
      def("delay", _parent->bridge_delay);  // milliseconds (default 500 ms)
      def("src", _parent->bridge_pkt_src); // 0 = logTx, 1 = logRx (default logTx)
      def("baud", _parent->bridge_baud);   // 9600, 19200, 38400, 57600, 115200 (default 115200)
      def("ch", _parent->bridge_channel); // 1-14 (ESP-NOW only)
      def("secret", _parent->bridge_secret, sizeof(_parent->bridge_secret)); // for XOR encryption of bridge packets (ESP-NOW only)
      def("txpwr", _parent->bridge_tx_power); // dBm (nRF52 2.4GHz bridge only)
    }
  public:
    BridgePrefs(NodePrefs* parent) : _parent(parent) { }
  };
  BridgePrefs bridge;

  class GPSPrefs : public CommonGpsPrefs {
    NodePrefs* _parent;
  protected:
    void structure() override {
      def("en", _parent->gps_enabled); // boolean
      def("int", _parent->gps_interval);   // interval in seconds
      def("period", _parent->gps_period);  // periodic acquisition interval in seconds
      def("adv_loc", _parent->advert_loc_policy);
      def("ffix", _parent->gps_first_fix);
#ifdef GPS_GUARD
      def("fence", _parent->gps_fence);
      def("guard", _parent->gps_guard);
#endif
    }
  public:
    GPSPrefs(NodePrefs* parent) : _parent(parent) { }
    bool isGpsEnabled() const override { return _parent->gps_enabled; }
    void setGpsEnabled(bool enabled) override { _parent->gps_enabled = enabled; markDirty(); }
    uint32_t getGpsPeriod() const override { return _parent->gps_period; }
    void setGpsPeriod(uint32_t seconds) override { _parent->gps_period = seconds; markDirty(); }
    bool getFirstFixTimeout(uint32_t& seconds) const override {
      if (_parent->gps_first_fix < 0) return false;
      seconds = (uint32_t)_parent->gps_first_fix;
      return true;
    }
    void setFirstFixTimeout(uint32_t seconds) override { _parent->gps_first_fix = (int32_t)seconds; markDirty(); }
    bool getGuardFence(uint32_t& metres) const override {
      if (_parent->gps_fence < 0) return false;
      metres = (uint32_t)_parent->gps_fence;
      return true;
    }
    void setGuardFence(uint32_t metres) override { _parent->gps_fence = (int32_t)metres; markDirty(); }
    bool getGuardEnabled(bool& enabled) const override {
      enabled = _parent->gps_guard != 0;
      return true;
    }
    void setGuardEnabled(bool enabled) override { _parent->gps_guard = enabled ? 1 : 0; markDirty(); }
    bool getGuardReference(double& lat, double& lon) const override {
      lat = _parent->node_lat;
      lon = _parent->node_lon;
      return true;
    }
  };
  GPSPrefs gps;

  class PowerPrefs : public ConfigSerializer {
    NodePrefs* _parent;
  protected:
    void structure() override {
      def("adc_mult", _parent->adc_multiplier);
      def("ina_shunt", _parent->ina_shunt_mohm);
      def("ina_coul", _parent->ina_coulomb);
      def("pwr_sav_en", _parent->powersaving_enabled);
      def("bicon", _parent->batt_icon);
      def("bicon_lo", _parent->batt_icon_lo);
      def("bicon_hi", _parent->batt_icon_hi);
    }
  public:
    PowerPrefs(NodePrefs* parent) : _parent(parent) { }
  };
  PowerPrefs power;

  class RepeatPrefs : public ConfigSerializer {
    NodePrefs* _parent;
  protected:
    void structure() override {
      def("disable", _parent->disable_fwd);
      def("f_max", _parent->flood_max);
      def("f_max_uns", _parent->flood_max_unscoped);
      def("f_max_adv", _parent->flood_max_advert);
      def("loop", _parent->loop_detect);
      def("fair_en", _parent->fairness_enabled);
      def("f_deny", _parent->filter_deny, sizeof(_parent->filter_deny));
      def("f_dhash", (void*)_parent->deny_hash, sizeof(_parent->deny_hash));
      def("f_dhash_n", _parent->deny_hash_n);
      def("f_dhash_s", (void*)_parent->deny_hash_secs, sizeof(_parent->deny_hash_secs));
      def("f_dpath", (void*)_parent->deny_path, sizeof(_parent->deny_path));
      def("f_dpath_l", (void*)_parent->deny_path_len, sizeof(_parent->deny_path_len));
      def("f_dpath_n", _parent->deny_path_n);
      for (int i = 0; i < 24; i++) {
        char k[8];
        snprintf(k, sizeof(k), "f_fl%d", i);
        def(k, (void*)_parent->flow_rec[i], sizeof(_parent->flow_rec[i]));
      }
      def("f_age", _parent->filter_age_min);
      def("f_dry", _parent->filter_dry_run);
      def("fair_gcap", _parent->fair_group_cap);
      def("fair_scap", _parent->fair_sender_cap);
      def("fair_acap", _parent->fair_advert_cap);
      def("fair_grf", _parent->fair_group_refill_s);
      def("fair_srf", _parent->fair_sender_refill_s);
      def("fair_arf", _parent->fair_advert_refill_s);
      def("fair_advh", _parent->fair_advert_hours);
      def("fair_dry", _parent->fair_dry_run);
    }
  public:
    RepeatPrefs(NodePrefs* parent) : _parent(parent) { }
  };
  RepeatPrefs repeat;

  class RoomPrefs : public ConfigSerializer {
    NodePrefs* _parent;
  protected:
    void structure() override {
      def("rd_only", _parent->allow_read_only);
    }
  public:
    RoomPrefs(NodePrefs* parent) : _parent(parent) { }
  };
  RoomPrefs room;

  DynamicConfigSerializer custom;

protected:
  void structure() override {
    def("name", node_name, sizeof(node_name));
    def("pass", password, sizeof(password));
    def("guest", guest_password, sizeof(guest_password));
    def("ro_pass", ro_password, sizeof(ro_password));
    def("owner", owner_info, sizeof(owner_info));
    def("adv_int", advert_interval);
    def("f_adv_int", flood_advert_interval);
    def("lat", node_lat);
    def("lon", node_lon);
    def("radio", radio);
    def("bridge", bridge);
    def("gps", gps);
    def("repeat", repeat);
    def("room", room);
    def("power", power);
    def("custom", custom);
  }

public:
  NodePrefs() : ConfigSerializer(), bridge(this), gps(this), radio(this), power(this), repeat(this), room(this), custom(&radio) {
    node_name[0] = 0;
    password[0] = 0;
    guest_password[0] = 0;
    ro_password[0] = 0;
    bridge_secret[0] = 0;
    owner_info[0] = 0;
    filter_deny[0] = 0;
    memset(deny_hash, 0, sizeof(deny_hash));
    memset(deny_hash_secs, 0, sizeof(deny_hash_secs));
    memset(deny_path, 0, sizeof(deny_path));
    memset(deny_path_len, 0, sizeof(deny_path_len));
    memset(flow_rec, 0, sizeof(flow_rec));
  }

  CommonRadioPrefs* getRadioPrefs() { return &radio; }
  CommonGpsPrefs* getGpsPrefs() { return &gps; }
  KeyValueStore* getCustom() { return &custom; }

  bool isDirty() const override { return ConfigSerializer::isDirty() || radio.isDirty() || gps.isDirty() || custom.isDirty(); }
  void clearDirty() override { ConfigSerializer::clearDirty(); radio.clearDirty(); gps.clearDirty(); custom.clearDirty(); }
};

class CommonCLICallbacks {
public:
  virtual void savePrefs() = 0;
  virtual const char* getFirmwareVer() = 0;
  virtual const char* getBuildDate() = 0;
  virtual const char* getRole() = 0;
  virtual bool formatFileSystem() = 0;
  virtual void sendSelfAdvertisement(int delay_millis, bool flood) = 0;
  virtual void updateAdvertTimer() = 0;
  virtual void updateFloodAdvertTimer() = 0;

  // Fired after a CLI command changes node identity or position ("set name",
  // "set lat", "set lon", "gps setloc"), so the app can react to the change.
  virtual void onNodeConfigChanged() {
    // no op by default
  }
  virtual void setLoggingOn(bool enable) = 0;
  virtual void eraseLogFile() = 0;
  virtual void dumpLogFile() = 0;
  virtual void setTxPower(int8_t power_dbm) = 0;
  virtual void formatNeighborsReply(char *reply) = 0;
  virtual void removeNeighbor(const uint8_t* pubkey, int key_len) {
    // no op by default
  };
  virtual void formatStatsReply(char *reply) = 0;
  virtual void formatRadioStatsReply(char *reply) = 0;
  virtual void formatPacketStatsReply(char *reply) = 0;
  virtual mesh::LocalIdentity& getSelfId() = 0;
  virtual void saveIdentity(const mesh::LocalIdentity& new_id) = 0;
  virtual void clearStats() = 0;
  virtual void applyTempRadioParams(float freq, float bw, uint8_t sf, uint8_t cr, int timeout_mins) = 0;

  virtual void startRegionsLoad() {
    // no op by default
  }
  virtual bool saveRegions() {
    return false;
  }
  virtual void onDefaultRegionChanged(const RegionEntry* r) {
    // no op by default
  }

  virtual void setBridgeState(bool enable) {
    // no op by default
  };

  virtual void restartBridge() {
    // no op by default
  };

  virtual bool setRxBoostedGain(bool enable) {
    return false; // CommonCLI reports unsupported if not overridden by wrapper
  };

  #if defined(USE_LR2021)
  virtual bool configSideDetectors(const uint8_t sideDetSFs[], uint8_t num, float bw) {
    return false; // Override in wrapper
  } 
  #endif
};

class CommonCLI {
  mesh::RTCClock* _rtc;
  NodePrefs* _prefs;
  CommonCLICallbacks* _callbacks;
  mesh::MainBoard* _board;
  SensorManager* _sensors;
  RegionMap* _region_map;
  ClientACL* _acl;
  char tmp[PRV_KEY_SIZE*2 + 4];
  // Name handed to AdvertDataBuilder, which keeps the pointer until encodeTo();
  // it has to outlive buildAdvertData(), hence a member and not a local.
  char _adv_name[sizeof(NodePrefs::node_name) + 8];
  uint8_t _batt_level = 0;  // hysteresis state, see BatteryIcon.h
  bool _save_failed = false;   // CUSTOM (TeTeHacko): see SaveReport

  mesh::RTCClock* getRTCClock() { return _rtc; }
  const char* advertName(size_t budget);
  size_t nameBudget() const;
  void savePrefs();
  void loadPrefsInt(FILESYSTEM* _fs, const char* filename);

  void handleRegionCmd(char* command, char* reply);
  void handleGetCmd(uint32_t sender_timestamp, char* command, char* reply);
  void handleSetCmd(uint32_t sender_timestamp, char* command, char* reply);

public:
  CommonCLI(mesh::MainBoard& board, mesh::RTCClock& rtc, SensorManager& sensors, RegionMap& region_map, ClientACL& acl, NodePrefs* prefs, CommonCLICallbacks* callbacks)
      : _board(&board), _rtc(&rtc), _sensors(&sensors), _region_map(&region_map), _acl(&acl), _prefs(prefs), _callbacks(callbacks) { }

  void loadPrefs(FILESYSTEM* _fs);
  bool savePrefs(FILESYSTEM* _fs);
  void handleCommand(uint32_t sender_timestamp, char* command, char* reply);
  uint8_t buildAdvertData(uint8_t node_type, uint8_t* app_data);

  // CUSTOM (TeTeHacko): a command must not answer OK for a value that did not
  // reach flash. savePrefs() records a failed write itself, the other saves
  // call saveFailed(); SaveReport, declared by the node's command handler,
  // then replaces the reply. "Err..." is what tools read as a failure.
  void saveFailed() { _save_failed = true; }
  class SaveReport {
    CommonCLI& _cli;
    char* _reply;
  public:
    SaveReport(CommonCLI& cli, char* reply) : _cli(cli), _reply(reply) { cli._save_failed = false; }
    ~SaveReport() {
      if (!_cli._save_failed) return;
      // a value that waits for a reboot is lost by it, not in force until then
      strcpy(_reply, strstr(_reply, "reboot to apply") ? "Error: not saved"
                                                     : "Error: not saved, applies only until reboot");
    }
  };
};
