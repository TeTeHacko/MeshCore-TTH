#define HOST_REAL_COMMONCLI
#define HOST_OWN_MAINT
#include "NodeHost.h"
#include "../../examples/simple_sensor/TimeSeriesData.cpp"
#include "../../examples/simple_sensor/SensorMesh.cpp"
#include "NodeHostImpl.h"
#include "helpers/CommonCLI.cpp"

// What NodeMaintenance does with `set radio.silence`: the value goes into the
// prefs, is saved through the node, and the command answers OK.
static CommonCLICallbacks* host_node;
static bool hostSilence(const char* command, char* reply) {
  if (strncmp(command, "set radio.silence ", 18) != 0) return false;
  host_node->savePrefs();
  strcpy(reply, "OK");
  return true;
}
bool maintHandleCommand(uint32_t, const char*, char*) { return false; }   // not the sensor's way in

struct Node : public SensorMesh {
  template <typename... A> Node(A&&... a) : SensorMesh(a...) { host_node = this; }
  void console(char* cmd, char* reply) { handleCommand(nullptr, 0, cmd, reply); }
  // examples/simple_sensor/main.cpp hands the command to NodeMaintenance here
  bool handleCustomCommand(uint32_t, char* command, char* reply) override { return hostSilence(command, reply); }
  void onSensorDataRead() override {}
  int querySeriesData(uint32_t, uint32_t, MinMaxAvg[], int) override { return 0; }
};

#include "SaveErrors.h"
