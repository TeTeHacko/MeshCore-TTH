#pragma once

// Host stand-in for Adafruit Bluefruit, enough to compile
// src/helpers/nrf52/SerialBLEInterface.cpp. The test plays both sides: it calls
// the callbacks the interface registers, and it stands in for the FreeRTOS
// scheduler (the Bluefruit callback task preempts the loop task).

#include <Arduino.h>
#include <cstddef>
#include <cstdint>
#include <cstring>
#include <deque>
#include <vector>


// SerialBLEInterface.cpp includes "ble_gap.h", and on the host that finds the
// SoftDevice header of lib/nrf52 (SVC calls, ARM only): its include guard is
// taken here, and what the interface uses of it follows.
#define BLE_GAP_H__

#define NRF_SUCCESS                          0
#define BLE_CONN_HANDLE_INVALID              0xFFFF
#define BLE_GAP_EVT_CONN_PARAM_UPDATE_REQUEST 0x1F
#define BLE_GAP_ADV_FLAGS_LE_ONLY_GENERAL_DISC_MODE 0x06
#define BLE_GAP_SEC_STATUS_SUCCESS           0

struct ble_gap_addr_t { uint8_t addr[6]; };
struct ble_gap_conn_params_t {
  uint16_t min_conn_interval, max_conn_interval, slave_latency, conn_sup_timeout;
};
struct ble_evt_t {
  struct { uint16_t evt_id; } header;
  struct {
    struct {
      uint16_t conn_handle;
      struct { struct { ble_gap_conn_params_t conn_params; } conn_param_update_request; } params;
    } gap_evt;
  } evt;
};

inline uint32_t sd_ble_gap_conn_param_update(uint16_t, const ble_gap_conn_params_t*) { return NRF_SUCCESS; }
inline uint32_t sd_ble_gap_addr_get(ble_gap_addr_t*) { return 1; }
inline uint32_t sd_ble_gap_ppcp_set(const ble_gap_conn_params_t*) { return NRF_SUCCESS; }
inline uint32_t sd_ble_gap_adv_addr_get(uint8_t, ble_gap_addr_t*) { return NRF_SUCCESS; }
inline uint32_t sd_ble_gap_disconnect(uint16_t, uint8_t) { return NRF_SUCCESS; }

#define SECMODE_ENC_WITH_MITM 0
#define BANDWIDTH_MAX         0

namespace ble_mock {
inline int scheduler_suspended = 0;
inline void (*pending_task)() = nullptr;
inline std::deque<std::vector<uint8_t>> rx;   // writes of the central not yet read
inline void (*rx_cb)(uint16_t) = nullptr;
inline void (*connect_cb)(uint16_t) = nullptr;
inline void (*secured_cb)(uint16_t) = nullptr;

// A higher priority task becomes ready: it runs at once, unless the scheduler
// is suspended.
inline void preempt(void (*task)()) {
  if (scheduler_suspended) pending_task = task;
  else task();
}
}

inline void vTaskSuspendAll() { ble_mock::scheduler_suspended++; }
inline int32_t xTaskResumeAll() {
  if (--ble_mock::scheduler_suspended == 0 && ble_mock::pending_task) {
    auto task = ble_mock::pending_task;
    ble_mock::pending_task = nullptr;
    task();
  }
  return 0;
}

struct BLEConnection {
  bool connected() { return true; }
};

struct BLEDfu {
  void setPermission(int, int) {}
  void begin() {}
};

struct BLEUart {
  void setPermission(int, int) {}
  void begin() {}
  void setRxCallback(void (*cb)(uint16_t)) { ble_mock::rx_cb = cb; }
  void flush() { ble_mock::rx.clear(); }
  int available() { return ble_mock::rx.empty() ? 0 : (int)ble_mock::rx.front().size(); }
  int read() {
    if (ble_mock::rx.empty()) return -1;
    auto& f = ble_mock::rx.front();
    int c = f.front();
    f.erase(f.begin());
    if (f.empty()) ble_mock::rx.pop_front();
    return c;
  }
  size_t readBytes(uint8_t* dest, size_t len) {
    size_t n = 0;
    while (n < len && available() > 0) dest[n++] = (uint8_t)read();
    return n;
  }
  size_t write(const uint8_t*, size_t len) { return len; }
};

struct BluefruitClass {
  struct {
    void setMITM(bool) {}
    void setPIN(const char*) {}
    void setIOCaps(bool, bool, bool) {}
    void setPairPasskeyCallback(bool (*)(uint16_t, uint8_t const[6], bool)) {}
    void setPairCompleteCallback(void (*)(uint16_t, uint8_t)) {}
    void setSecuredCallback(void (*cb)(uint16_t)) { ble_mock::secured_cb = cb; }
  } Security;
  struct {
    void setConnectCallback(void (*cb)(uint16_t)) { ble_mock::connect_cb = cb; }
    void setDisconnectCallback(void (*)(uint16_t, uint8_t)) {}
  } Periph;
  struct {
    void addFlags(int) {}
    void addTxPower() {}
    void addService(BLEUart&) {}
    void restartOnDisconnect(bool) {}
    void setInterval(int, int) {}
    void setFastTimeout(int) {}
    void start(int) {}
    void stop() {}
  } Advertising;
  struct {
    void addName() {}
  } ScanResponse;

  BLEConnection conn;
  void autoConnLed(bool) {}
  void configPrphBandwidth(int) {}
  void begin() {}
  void setTxPower(int) {}
  void setName(const char*) {}
  void setEventCallback(void (*)(ble_evt_t*)) {}
  int connected() { return 1; }
  BLEConnection* Connection(uint16_t) { return &conn; }
};

inline BluefruitClass Bluefruit;
