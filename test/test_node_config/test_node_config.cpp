// What a node puts in its advert for each location policy, and that the CLI
// commands which change name or position fire onNodeConfigChanged(). Runs the
// real CommonCLI.cpp on the repeater role.

#define HOST_REAL_COMMONCLI
#include "NodeHost.h"
#include "../../examples/simple_repeater/MyMesh.cpp"
#include "NodeHostImpl.h"
#include "helpers/CommonCLI.cpp"
#include <gtest/gtest.h>

struct Node : public MyMesh {
  int config_changes = 0;
  template <typename... A> Node(A&&... a) : MyMesh(a...) {}
  void onNodeConfigChanged() override { config_changes++; }
  void console(const char* cmd) {
    char line[64], reply[300] = "";
    strcpy(line, cmd);   // the handler may write into the command
    handleCommand(0, line, reply);
  }
};

struct Rig {
  ArduinoMillis ms;
  StdRNG rng;
  VolatileRTCClock rtc;
  SimpleMeshTables tables;
  Node node{board, radio_driver, ms, rng, rtc, tables};
};

TEST(Advert, ShareWithoutSensedPositionFallsBackToConfigured) {
  NodePrefs prefs;
  strcpy(prefs.node_name, "n");
  prefs.advert_loc_policy = ADVERT_LOC_SHARE;
  prefs.node_lat = 50.5;
  prefs.node_lon = 13.25;
  TransportKeyStore keys;
  RegionMap regions(keys);
  ClientACL acl;
  VolatileRTCClock rtc;
  SensorManager sensed;
  CommonCLI cli(board, rtc, sensed, regions, acl, &prefs, nullptr);
  uint8_t data[MAX_ADVERT_DATA_SIZE];

  AdvertDataParser no_fix(data, cli.buildAdvertData(ADV_TYPE_REPEATER, data));
  EXPECT_DOUBLE_EQ(no_fix.getLat(), 50.5);
  EXPECT_DOUBLE_EQ(no_fix.getLon(), 13.25);
  EXPECT_STREQ(no_fix.getName(), "n");

  sensed.node_lat = 49.5;   // a fix
  sensed.node_lon = 0;      // on the meridian is still a position
  AdvertDataParser fix(data, cli.buildAdvertData(ADV_TYPE_REPEATER, data));
  EXPECT_DOUBLE_EQ(fix.getLat(), 49.5);
  EXPECT_DOUBLE_EQ(fix.getLon(), 0);
}

TEST(ConfigChanged, FiresForNameAndAcceptedPositionOnly) {
  InternalFS.files.clear();
  // A node never frees its packet pool: keep it reachable, or LeakSanitizer reports it.
  static Rig* rig = new Rig;
  rig->node.begin(&InternalFS);

  rig->node.console("set name alpha");
  rig->node.console("set lat 50.5");
  rig->node.console("set lon 13.25");
  EXPECT_EQ(rig->node.config_changes, 3);

  rig->node.console("set lat 91");    // out of range
  rig->node.console("set lon abc");
  rig->node.console("set name a[b");  // bad chars
  EXPECT_EQ(rig->node.config_changes, 3);
}

int main(int argc, char** argv) {
  ::testing::InitGoogleTest(&argc, argv);
  return RUN_ALL_TESTS();
}
