#pragma once

// A command whose setting did not reach flash must not answer OK. One body for
// the three roles, run through the role's handleCommand() and the real
// CommonCLI.cpp: the test defines `Node`, a subclass of the role under test,
// with
//   void console(char* cmd, char* reply)   the local console
// and includes this file last. `set radio.silence` lives in NodeMaintenance,
// which saves through the same callback; hostSilence() of the test stands in.

#include <gtest/gtest.h>
#include <string>
#include <vector>

namespace {

const char* NOT_SAVED_UNTIL_REBOOT = "Error: not saved, applies only until reboot";
const char* NOT_SAVED = "Error: not saved";
const std::string ADMIN_PUB(PUB_KEY_SIZE * 2, '7');
const std::string NEW_IDENTITY_CMD = std::string("set prv") + ".key " + std::string(PRV_KEY_SIZE * 2, '5');

struct Rig {
  ArduinoMillis ms;
  StdRNG rng;
  VolatileRTCClock rtc;
  SimpleMeshTables tables;
  Node node{board, radio_driver, ms, rng, rtc, tables};
};

class SaveErrors : public ::testing::Test {
protected:
  Node* node;

  void SetUp() override {
    g_mock_millis = 1000;
    InternalFS.files.clear();
    InternalFS.fail_writes = false;
    host_identity_save_fails = host_region_save_fails = false;
    // A node lives until power-off and never frees its packet pool: keep each one
    // reachable to the very end, or LeakSanitizer reports the pool.
    static std::vector<Rig*>& rigs = *new std::vector<Rig*>;
    rigs.push_back(new Rig);
    node = &rigs.back()->node;
    node->begin(&InternalFS);
  }

  std::string run(const std::string& cmd) {
    std::string line = cmd;
    line.resize(cmd.size() + 8);   // the handler may write into the command
    line[cmd.size()] = 0;
    char reply[300] = "";
    node->console(&line[0], reply);
    return reply;
  }
};

TEST_F(SaveErrors, SavedSettingAnswersOk) {
  EXPECT_EQ(run("set name alpha"), "OK");
  EXPECT_EQ(run("set radio 869.85,62.5,7,5"), "OK - reboot to apply");
  EXPECT_EQ(run("setperm " + ADMIN_PUB + " 3"), "OK");
  EXPECT_EQ(InternalFS.files.count("/prefs.json"), 1u);
  EXPECT_EQ(InternalFS.files.count("/s_contacts"), 1u) << "setperm is on flash when it answers";
}

TEST_F(SaveErrors, UnsavedSettingIsAnError) {
  InternalFS.fail_writes = true;
  EXPECT_EQ(run("set name alpha"), NOT_SAVED_UNTIL_REBOOT);
  EXPECT_EQ(run("set tx 2"), NOT_SAVED_UNTIL_REBOOT);
  EXPECT_EQ(run("password newpass"), NOT_SAVED_UNTIL_REBOOT);
}

TEST_F(SaveErrors, ValueThatWaitsForARebootIsNotInForce) {
  InternalFS.fail_writes = true;
  EXPECT_EQ(run("set radio 869.85,62.5,7,5"), NOT_SAVED);
}

TEST_F(SaveErrors, ThePrefixOfTheCompanionSurvives) {
  InternalFS.fail_writes = true;
  EXPECT_EQ(run("a7|set name alpha"), std::string("a7|") + NOT_SAVED_UNTIL_REBOOT);
}

TEST_F(SaveErrors, TheMaintenanceHookIsCovered) {
  InternalFS.fail_writes = true;
  EXPECT_EQ(run("set radio.silence 30"), NOT_SAVED_UNTIL_REBOOT);
}

TEST_F(SaveErrors, UnsavedAclIsAnError) {
  InternalFS.fail_writes = true;
  EXPECT_EQ(run("setperm " + ADMIN_PUB + " 3"), NOT_SAVED_UNTIL_REBOOT);
}

TEST_F(SaveErrors, UnsavedIdentityIsAnError) {
  host_identity_save_fails = true;
  EXPECT_EQ(run(NEW_IDENTITY_CMD), NOT_SAVED);
}

TEST_F(SaveErrors, UnsavedRegionsAreAnError) {
  host_region_save_fails = true;
  EXPECT_EQ(run("region default <null>"), NOT_SAVED_UNTIL_REBOOT);
}

TEST_F(SaveErrors, TheNextCommandAnswersNormally) {
  InternalFS.fail_writes = true;
  run("set name alpha");
  InternalFS.fail_writes = false;
  EXPECT_EQ(run("set name beta"), "OK");
  InternalFS.fail_writes = true;
  run("set name gamma");
  EXPECT_EQ(run("get name"), "> gamma") << "a command that saves nothing is not an error";
}

}  // namespace

int main(int argc, char** argv) {
  ::testing::InitGoogleTest(&argc, argv);
  return RUN_ALL_TESTS();
}
