#pragma once

#include <cstdint>
#include <cstddef>

using RadioLibIrqFlags_t = uint32_t;
using RadioLibTime_t = unsigned long;   // as RadioLib TypeDef.h

#define RADIOLIB_ERR_NONE                 0
#define RADIOLIB_ERR_UNSUPPORTED         -2
#define RADIOLIB_ERR_CRC_MISMATCH        -7
#define RADIOLIB_ERR_LORA_HEADER_DAMAGED -16
#define RADIOLIB_ERR_WRONG_MODEM         -20
#define RADIOLIB_CHANNEL_FREE            0

#define RADIOLIB_IRQ_RX_DONE             1
#define RADIOLIB_IRQ_PREAMBLE_DETECTED   2
#define RADIOLIB_IRQ_HEADER_VALID        4
#define RADIOLIB_IRQ_HEADER_ERR          5
#define RADIOLIB_IRQ_CRC_ERR             6
#define RADIOLIB_IRQ_TIMEOUT             9

#define RADIOLIB_IRQ_RX_DEFAULT_FLAGS    ((1UL << RADIOLIB_IRQ_RX_DONE) | (1UL << RADIOLIB_IRQ_CRC_ERR) | (1UL << RADIOLIB_IRQ_HEADER_ERR) | (1UL << RADIOLIB_IRQ_HEADER_VALID))
#define RADIOLIB_IRQ_RX_DEFAULT_MASK     (1UL << RADIOLIB_IRQ_RX_DONE)

class PhysicalLayer {
public:
  virtual ~PhysicalLayer() = default;
  virtual void setPacketReceivedAction(void (*func)(void)) { (void)func; }
  virtual int16_t setPreambleLength(size_t len) { (void)len; return RADIOLIB_ERR_NONE; }
  virtual int32_t random(int32_t max) { (void)max; return 1; }
  virtual uint8_t randomByte() { return 0; }
  virtual int16_t setOutputPower(int8_t power) { (void)power; return RADIOLIB_ERR_NONE; }
  virtual int16_t standby() { return RADIOLIB_ERR_NONE; }
  virtual int16_t sleep() { return RADIOLIB_ERR_NONE; }
  virtual int16_t clearIrqFlags(RadioLibIrqFlags_t irq) { (void)irq; return RADIOLIB_ERR_NONE; }
  virtual RadioLibIrqFlags_t getIrqFlags() { return 0; }
  virtual bool checkIrq(uint8_t irq) { (void)irq; return false; }
  virtual int16_t startReceive() { return RADIOLIB_ERR_NONE; }
  virtual size_t getPacketLength(bool update = true) { (void)update; return 0; }
  virtual int16_t readData(uint8_t* data, size_t len) { (void)data; (void)len; return RADIOLIB_ERR_NONE; }
  virtual float getSNR() { return 0.0f; }
  virtual float getRSSI() { return -100.0f; }
  virtual RadioLibTime_t getTimeOnAir(size_t len) { (void)len; return 100000; }
  virtual int16_t startTransmit(uint8_t* data, size_t len) { (void)data; (void)len; return RADIOLIB_ERR_NONE; }
  virtual int16_t finishTransmit() { return RADIOLIB_ERR_NONE; }
  virtual int16_t scanChannel() { return RADIOLIB_CHANNEL_FREE; }
};
