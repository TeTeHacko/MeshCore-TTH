// The nRF52 BLE receive queue: a write of the app arriving while the loop is
// taking a frame out of the queue.
//
// The write is put in the middle of the shift without touching the code under
// test: the upper half of the queue sits in a page that is not accessible, so the
// shift faults there with the lower half already moved. The fault handler opens
// the page and makes the Bluefruit callback task ready -- it has a higher
// priority than the loop, so it runs right there unless the scheduler is
// suspended -- and the interrupted copy then goes on.

#include <gtest/gtest.h>
#include <signal.h>
#include <sys/mman.h>
#include <unistd.h>
#include <new>
#include <string>
#include <vector>

#include "helpers/nrf52/SerialBLEInterface.cpp"

namespace {

constexpr uint16_t HANDLE = 1;
constexpr int QUEUED = 30;            // frames waiting when the write comes
constexpr int FIRST_PROTECTED = 20;   // queue slot the shift faults on
constexpr size_t SLOT = 1 + MAX_FRAME_SIZE;

uint8_t* guard;
size_t guard_len;
volatile sig_atomic_t fired;

void deliver(const std::string& frame) {
  ble_mock::rx.emplace_back(frame.begin(), frame.end());
  ble_mock::rx_cb(HANDLE);
}

void lateWrite() { deliver("late"); }

void onFault(int, siginfo_t* info, void*) {
  uint8_t* addr = (uint8_t*)info->si_addr;
  if (fired || addr < guard || addr >= guard + guard_len) {
    signal(SIGSEGV, SIG_DFL);   // a real crash: let it be one
    return;
  }
  fired = 1;
  mprotect(guard, guard_len, PROT_READ | PROT_WRITE);
  ble_mock::preempt(lateWrite);
}

std::string readFrame(SerialBLEInterface& ble) {
  uint8_t buf[MAX_FRAME_SIZE];
  size_t len = ble.checkRecvFrame(buf);
  return std::string((const char*)buf, len);
}

}  // namespace

TEST(BleRecvQueue, WriteDuringShiftIsNeitherLostNorDoubled) {
  const size_t page = sysconf(_SC_PAGESIZE);
  const size_t pages = (sizeof(SerialBLEInterface) / page + 2) * 2;
  uint8_t* map = (uint8_t*)mmap(nullptr, pages * page, PROT_READ | PROT_WRITE, MAP_PRIVATE | MAP_ANONYMOUS, -1, 0);
  ASSERT_NE((void*)MAP_FAILED, (void*)map);

  guard = map + (pages / 2) * page;
  guard_len = (pages / 2) * page;

  // recv_queue is the last member: place the object so that slot FIRST_PROTECTED
  // of it starts at about the guard page
  size_t queue_at = sizeof(SerialBLEInterface) - BLE_RECV_QUEUE_SIZE * SLOT;
  size_t before = queue_at + FIRST_PROTECTED * SLOT;
  before -= before % alignof(SerialBLEInterface);
  SerialBLEInterface* ble = new (guard - before) SerialBLEInterface();

  char name[32] = "test";
  ble->begin("", name, 123456);
  ble_mock::connect_cb(HANDLE);
  ble_mock::secured_cb(HANDLE);

  std::vector<std::string> sent;
  for (int i = 0; i < QUEUED; i++) {
    sent.push_back("frame " + std::to_string(i));
    deliver(sent.back());
  }
  sent.push_back("late");

  struct sigaction act = {}, old = {};
  act.sa_sigaction = onFault;
  act.sa_flags = SA_SIGINFO;
  sigaction(SIGSEGV, &act, &old);
  fired = 0;
  ASSERT_EQ(0, mprotect(guard, guard_len, PROT_NONE));

  std::vector<std::string> got;
  got.push_back(readFrame(*ble));
  sigaction(SIGSEGV, &old, nullptr);

  ASSERT_EQ(1, fired) << "the shift never reached the protected slots";
  EXPECT_EQ(0, ble_mock::scheduler_suspended);

  for (std::string f = readFrame(*ble); !f.empty(); f = readFrame(*ble)) got.push_back(f);
  EXPECT_EQ(sent, got);

  ble->~SerialBLEInterface();
  munmap(map, pages * page);
}

int main(int argc, char** argv) {
  ::testing::InitGoogleTest(&argc, argv);
  return RUN_ALL_TESTS();
}
