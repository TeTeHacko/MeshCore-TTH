// `region load` rebuilds the region list; what the operator set besides the list
// (the wildcard flood flag, the home and the default region) must stay. The real
// repeater console, CommonCLI and RegionMap.

#define HOST_REAL_COMMONCLI
#define HOST_REAL_REGIONMAP
#define HOST_OWN_MAINT
#include "NodeHost.h"
#include "../../examples/simple_repeater/MyMesh.cpp"
#include "NodeHostImpl.h"
#include "helpers/CommonCLI.cpp"
#include <gtest/gtest.h>
#include <string>

bool maintHandleCommand(uint32_t, const char*, char*) { return false; }

struct Node : public MyMesh {
  using MyMesh::MyMesh;
  std::string run(const std::string& command) {
    char cmd[160], reply[256] = {0};
    snprintf(cmd, sizeof(cmd), "%s", command.c_str());
    handleCommand(0, cmd, reply);
    return reply;
  }
};

TEST(RegionLoad, KeepsWildcardHomeAndDefault) {
  ArduinoMillis ms;
  StdRNG rng;
  VolatileRTCClock rtc;
  SimpleMeshTables tables;
  // never destroyed: a node lives until power-off and keeps its packet pool
  static Node& node = *new Node(board, radio_driver, ms, rng, rtc, tables);
  InternalFS.files.clear();
  node.begin(&InternalFS);

  node.run("region put cz");
  node.run("region put plzen cz");
  node.run("region home plzen");
  node.run("region default cz");
  ASSERT_EQ("OK", node.run("region denyf *"));

  const std::string wildcard = node.run("region get *");
  const std::string home = node.run("region home");
  const std::string def = node.run("region default");
  ASSERT_NE(std::string::npos, home.find("plzen"));
  ASSERT_NE(std::string::npos, def.find("cz"));

  node.run("region load");
  node.run(" cz F");
  node.run("  plzen F");
  ASSERT_EQ("OK - loaded 2 regions", node.run(""));

  EXPECT_EQ(wildcard, node.run("region get *"));
  EXPECT_EQ(home, node.run("region home"));
  EXPECT_EQ(def, node.run("region default"));
}

int main(int argc, char** argv) {
  ::testing::InitGoogleTest(&argc, argv);
  return RUN_ALL_TESTS();
}
