#pragma once

#include <stdint.h>

// One update per board. Only the worker touches the flash writer.
namespace FwEsp32 {
constexpr uint32_t SLOT = 0x330000;
constexpr uint32_t CAPACITY = 0x1fffe0; // units of 32 still fit the mesh u16
constexpr uint32_t WINDOW = 32768;
constexpr uint32_t BITMAP = (CAPACITY / 32 + 7) / 8;
extern uint8_t *stage, *ring;
extern const uint8_t *base;
extern uint32_t size;
extern uint8_t sha[32];

void begin();
void tick(bool rx);
bool available();
bool pending();
void activity();
bool stayAwake();
bool wifi();
bool claim();
void release();
void submit(void (*job)());
bool finished();
void startImage(uint32_t length);
void append(void *, const uint8_t *data, uint32_t length);
bool finishImage(const uint8_t expected[32]);
bool select();
}
