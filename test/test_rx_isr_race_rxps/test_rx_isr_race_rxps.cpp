// The same race in the build with the RX duty cycle, where recvRaw() re-arms
// through startRecv() (the images for our repeaters have it).
#define WITH_RX_POWERSAVING 1
#include "../test_rx_isr_race/test_rx_isr_race.cpp"
