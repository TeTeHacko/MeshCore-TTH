#pragma once

#include <RadioLib.h>
#include "MeshCore.h"
#ifdef WITH_RX_POWERSAVING
#include "RXPowerSaving.h"   // MC_TCXO_DELAY_US
#endif

#ifndef SX126X_REGISTER_PATCH
  #define SX126X_REGISTER_PATCH 1
#endif

class CustomSX1262 : public SX1262 {
  uint32_t _preambleMillis = 66;
  uint32_t _maxPayloadMillis = 3934;
  uint32_t _activityAt = 0;
  bool _headerSeen = false;

  public:
    CustomSX1262(Module *mod) : SX1262(mod) { }

    // CUSTOM (TeTeHacko): time on air from the LoRa settings RadioLib keeps in
    // memory, without SX126x::getTimeOnAir()'s GetPacketType SPI read. The
    // dispatcher asks for it on every loop while a packet waits to be sent; with
    // RX power saving the chip spends most of the time asleep, the read then
    // blocks on BUSY for the rest of the sleep window, and a read that fails
    // returns RADIOLIB_ERR_WRONG_MODEM, which as microseconds pushes the next TX
    // hours out (EasySkyMesh#141). MeshCore only ever runs the radio in LoRa
    // mode. Same computation as RadioLib's LoRa branch (7.7.1 / 7.8.1).
    RadioLibTime_t getTimeOnAir(size_t len) override {
      uint8_t cr = this->codingRate;
      // short and long interleaving share one formula: CR 0-4 and 5-7 map alike
      if (cr < 5) {
        cr = cr + 4;
      } else if (cr == 7) {
        cr = cr + 1;
      }
      DataRate_t dataRate = {};
      dataRate.lora.codingRate = cr;
      dataRate.lora.spreadingFactor = this->spreadingFactor;
      dataRate.lora.bandwidth = this->bandwidthKhz;
      PacketConfig_t packetConfig = {};
      packetConfig.lora.preambleLength = this->preambleLengthLoRa;
      packetConfig.lora.crcEnabled = (bool)this->crcTypeLoRa;
      packetConfig.lora.implicitHeader = this->headerType == RADIOLIB_SX126X_LORA_HEADER_IMPLICIT;
      packetConfig.lora.ldrOptimize = (bool)this->ldrOptimize;
      return calculateTimeOnAir(RADIOLIB_MODEM_LORA, dataRate, packetConfig, len);
    }

#ifdef WITH_RX_POWERSAVING
    // CUSTOM (TeTeHacko): RXPS support, from EasySkyMesh PowerSaving v18.
    // The sleep -> RX transition RadioLib subtracts from a duty-cycle sleep;
    // protected in the RadioLib base, read through here.
    uint32_t getTcxoDelay() const { return tcxoDelay; }

    // RadioLib's begin() installs a 5000 us TCXO startup delay, which is also the
    // floor of every duty-cycle sleep. MC_TCXO_DELAY_US (1600, 4x the worst of
    // five measured modules) is written afterwards and the RC calibrations redone.
    // Every variant reaches the radio through this class (std_init() calls it).
    int16_t begin(float freq = 434.0, float bw = 125.0, uint8_t sf = 9, uint8_t cr = 7,
                  uint8_t syncWord = RADIOLIB_SX126X_SYNC_WORD_PRIVATE, int8_t power = 10,
                  uint16_t preambleLength = 8, float tcxoVoltage = 1.6,
                  bool useRegulatorLDO = false) {
      int16_t state = SX1262::begin(freq, bw, sf, cr, syncWord, power, preambleLength,
                                    tcxoVoltage, useRegulatorLDO);
      if (state == RADIOLIB_ERR_NONE) state = applyMeshCoreTcxoDelay();
      return state;
    }

    // tcxoVoltage read back from the chip object: begin() zeroes it when it falls
    // back to an XTAL, and a TCXO supply on DIO3 of a board without one is worse
    // than a long delay.
    int16_t applyMeshCoreTcxoDelay() {
      if (tcxoVoltage <= 0.0f) return RADIOLIB_ERR_NONE;
      int16_t state = setTCXO(tcxoVoltage, MC_TCXO_DELAY_US);
      RADIOLIB_ASSERT(state);
      state = calibrate(RADIOLIB_SX126X_CALIBRATE_ALL);
      delay(50);
      return state;
    }

    int16_t startReceiveDutyCycle(uint32_t rxPeriod, uint32_t sleepPeriod,
                                  RadioLibIrqFlags_t irqFlags = RADIOLIB_IRQ_RX_DEFAULT_FLAGS,
                                  RadioLibIrqFlags_t irqMask = RADIOLIB_IRQ_RX_DEFAULT_MASK) {
      int16_t state = SX1262::startReceiveDutyCycle(rxPeriod, sleepPeriod, irqFlags, irqMask);
      if (state == RADIOLIB_ERR_NONE) {
        // RadioLib stages RX through standby, which leaves a host-controlled
        // RXEN switch in IDLE; set it back to RX for the whole duty cycle.
        this->mod->setRfSwitchState(Module::MODE_RX);
      }
      return state;
    }

    // BUSY is high in the duty cycle's sleep phase.
    bool isChipBusy() {
      uint32_t busy = this->mod->getGpio();
      return busy != RADIOLIB_NC && this->mod->hal->digitalRead(busy);
    }

    int16_t stopRTC() {
      uint8_t rtcStop = 0x00;
      int16_t state = writeRegister(RADIOLIB_SX126X_REG_RTC_CTRL, &rtcStop, 1);
      RADIOLIB_ASSERT(state);
      uint8_t rtcEvent = 0;
      state = readRegister(RADIOLIB_SX126X_REG_EVENT_MASK, &rtcEvent, 1);
      RADIOLIB_ASSERT(state);
      rtcEvent |= 0x02;
      return writeRegister(RADIOLIB_SX126X_REG_EVENT_MASK, &rtcEvent, 1);
    }
#endif

  #ifdef RP2040_PLATFORM
    bool std_init(SPIClassRP2040* spi = NULL)
  #else
    bool std_init(SPIClass* spi = NULL)
  #endif
    {
  #ifdef SX126X_DIO3_TCXO_VOLTAGE
      float tcxo = SX126X_DIO3_TCXO_VOLTAGE;
  #else
      float tcxo = 1.6f;
  #endif

  #ifdef LORA_CR
      uint8_t cr = LORA_CR;
  #else
      uint8_t cr = 5;
  #endif

  #ifdef SX126X_USE_REGULATOR_LDO
      constexpr bool useRegulatorLDO = SX126X_USE_REGULATOR_LDO;
  #else
      constexpr bool useRegulatorLDO = false;
  #endif

      MESH_DEBUG_PRINTLN("SX1262 regulator requested: %s", useRegulatorLDO ? "LDO" : "DC-DC");

  #if defined(P_LORA_SCLK)
    #ifdef NRF52_PLATFORM
      if (spi) { spi->setPins(P_LORA_MISO, P_LORA_SCLK, P_LORA_MOSI); spi->begin(); }
    #elif defined(RP2040_PLATFORM)
      if (spi) {
        spi->setMISO(P_LORA_MISO);
        //spi->setCS(P_LORA_NSS); // Setting CS results in freeze
        spi->setSCK(P_LORA_SCLK);
        spi->setMOSI(P_LORA_MOSI);
        spi->begin();
      }
    #else
      if (spi) spi->begin(P_LORA_SCLK, P_LORA_MISO, P_LORA_MOSI);
    #endif
  #endif
      int status = begin(LORA_FREQ, LORA_BW, LORA_SF, cr, RADIOLIB_SX126X_SYNC_WORD_PRIVATE, LORA_TX_POWER, 16, tcxo, useRegulatorLDO);
      // if radio init fails with -707/-706, try again with tcxo voltage set to 0.0f
      if (status == RADIOLIB_ERR_SPI_CMD_FAILED || status == RADIOLIB_ERR_SPI_CMD_INVALID) {
        MESH_DEBUG_PRINTLN("SX1262 init failed with error %d, retrying with TCXO at 0.0V", status);
        tcxo = 0.0f;
        status = begin(LORA_FREQ, LORA_BW, LORA_SF, cr, RADIOLIB_SX126X_SYNC_WORD_PRIVATE, LORA_TX_POWER, 16, tcxo, useRegulatorLDO);
      }
      if (status != RADIOLIB_ERR_NONE) {
        Serial.print("ERROR: radio init failed: ");
        Serial.println(status);
        return false;  // fail
      }
    
      setCRC(1);
  
  #ifdef SX126X_CURRENT_LIMIT
      setCurrentLimit(SX126X_CURRENT_LIMIT);
  #endif
  #ifdef SX126X_DIO2_AS_RF_SWITCH
      setDio2AsRfSwitch(SX126X_DIO2_AS_RF_SWITCH);
  #endif
  #ifdef SX126X_RX_BOOSTED_GAIN
      setRxBoostedGainMode(SX126X_RX_BOOSTED_GAIN);
  #endif
  #if defined(SX126X_RXEN) || defined(SX126X_TXEN)
    #ifndef SX126X_RXEN
      #define SX126X_RXEN RADIOLIB_NC
    #endif
    #ifndef SX126X_TXEN
      #define SX126X_TXEN RADIOLIB_NC
    #endif
      setRfSwitchPins(SX126X_RXEN, SX126X_TXEN);
  #endif 

      applyAgcLockupFix();

      MESH_DEBUG_PRINTLN("SX1262 status=0x%02X device_errors=0x%04X", getStatus(), getDeviceErrors());

      return true;  // success
    }

    // Prevent AGC lockup under strong off-channel interference. Choose the register at build time:
    //   -D SX126X_REGISTER_PATCH=1  bit 0 of register 0x8B5 (default)
    //   -D SX126X_REGISTER_PATCH=2  register 0x8A3, as in ST's LoRa driver for the STM32WL (same radio)
    //   -D SX126X_REGISTER_PATCH=0  neither
    void applyAgcLockupFix() {
    #if SX126X_REGISTER_PATCH == 2
      uint8_t r_data = 0;
      readRegister(0x8A3, &r_data, 1);
      r_data &= 0x01;
      writeRegister(0x8A3, &r_data, 1);
    #elif SX126X_REGISTER_PATCH
      uint8_t r_data = 0;
      readRegister(0x8B5, &r_data, 1);
      r_data |= 0x01;
      writeRegister(0x8B5, &r_data, 1);
    #endif
    }

    int16_t startReceive() override {
      // readData() and startReceive() clear the IRQ flags, so forget the previous packet too. Otherwise the
      // first isReceiving() poll after it can report a free channel while the next preamble is coming in.
      _activityAt = 0; _headerSeen = false;
      // include the PREAMBLE_DETECTED irq bit in reported flags
      return SX1262::startReceive(RADIOLIB_SX126X_RX_TIMEOUT_INF, RADIOLIB_IRQ_RX_DEFAULT_FLAGS | (1UL << RADIOLIB_IRQ_PREAMBLE_DETECTED), RADIOLIB_IRQ_RX_DEFAULT_MASK, 0);
    }

    bool isReceiving() {
      uint32_t irq = getIrqFlags();
      bool preamble = irq & RADIOLIB_SX126X_IRQ_PREAMBLE_DETECTED; // bit 2
      bool header   = irq & RADIOLIB_SX126X_IRQ_HEADER_VALID;      // bit 4
      bool hdrErr   = irq & RADIOLIB_SX126X_IRQ_HEADER_ERR;        // bit 5
      uint32_t now  = millis();
      if (hdrErr) {
        clearIrqFlags(RADIOLIB_SX126X_IRQ_PREAMBLE_DETECTED | RADIOLIB_SX126X_IRQ_HEADER_VALID | RADIOLIB_SX126X_IRQ_HEADER_ERR | RADIOLIB_SX126X_IRQ_SYNC_WORD_VALID);
        _activityAt = 0;
        _headerSeen = false;
        return false;
      }
      if (!header && _headerSeen) {
        // something cleared the header flag, reset our state.
        _activityAt = 0; _headerSeen = false;
        return false;
      }

      if (header) {
        if (!_headerSeen) { _headerSeen = true; _activityAt = now; };
        if (now - _activityAt > _maxPayloadMillis) {
          MESH_DEBUG_PRINTLN("Clearing header IRQ after %ums", _maxPayloadMillis);
          clearIrqFlags(RADIOLIB_SX126X_IRQ_PREAMBLE_DETECTED | RADIOLIB_SX126X_IRQ_HEADER_VALID | RADIOLIB_SX126X_IRQ_HEADER_ERR | RADIOLIB_SX126X_IRQ_SYNC_WORD_VALID);
          _activityAt = 0; _headerSeen = false;
          return false;
        }
        return true;
      }
      if (preamble) {
        if (_activityAt == 0) _activityAt = now;
        if (now - _activityAt > _preambleMillis) {
          clearIrqFlags(RADIOLIB_SX126X_IRQ_PREAMBLE_DETECTED);
          _activityAt = 0;
          MESH_DEBUG_PRINTLN("Clearing preamble IRQ after %ums", _preambleMillis);

          return false;
        }
        return true;
      }
      _activityAt = 0; _headerSeen = false;
      return false;
    }

    void setPreambleMillis(uint32_t preambleMillis) {
      _preambleMillis = preambleMillis;
      MESH_DEBUG_PRINTLN("Set _preambleMillis=%u", _preambleMillis);
    }
    void setMaxPayloadMillis(uint32_t payloadMillis) {
      _maxPayloadMillis = payloadMillis;
      MESH_DEBUG_PRINTLN("Set _maxPayloadMillis=%u", _maxPayloadMillis);
    }

    void resetReceivingState() {
      _activityAt = 0;
      _headerSeen = false;
    }

    bool getRxBoostedGainMode() {
      uint8_t rxGain = 0;
      readRegister(RADIOLIB_SX126X_REG_RX_GAIN, &rxGain, 1);
      return (rxGain == RADIOLIB_SX126X_RX_GAIN_BOOSTED);
    }

#ifdef RADIO_DIAG
    // CUSTOM (TeTeHacko): public views of SX126x commands RadioLib keeps
    // protected, for `radiostat` (RadioLibWrappers.cpp). Reads only.
    // SX126x::getStatus() reads ZERO data bytes and so always returns 0 (RadioLib
    // 7.7.1); the status comes back on the NOP after the opcode, done by hand.
    uint8_t diagStatus() {
  #ifdef P_LORA_NSS
      uint8_t out[2] = { RADIOLIB_SX126X_CMD_GET_STATUS, RADIOLIB_SX126X_CMD_NOP }, in[2] = { 0, 0 };
      uint32_t t0 = millis();
      while (mod->hal->digitalRead(mod->getGpio()) && millis() - t0 < 20) { }   // BUSY
      mod->hal->spiBeginTransaction();
      mod->hal->digitalWrite(P_LORA_NSS, mod->hal->GpioLevelLow);
      mod->hal->spiTransfer(out, 2, in);
      mod->hal->digitalWrite(P_LORA_NSS, mod->hal->GpioLevelHigh);
      mod->hal->spiEndTransaction();
      return in[1];
  #else
      return getStatus();
  #endif
    }
    uint16_t diagDeviceErrors() { return getDeviceErrors(); }
#endif
};