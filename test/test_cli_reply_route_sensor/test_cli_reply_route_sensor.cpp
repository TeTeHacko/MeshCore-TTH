#include "NodeHost.h"
#include "../../examples/simple_sensor/TimeSeriesData.cpp"
#include "../../examples/simple_sensor/SensorMesh.cpp"
#include "NodeHostImpl.h"

struct Node : public SensorMesh {
  using SensorMesh::SensorMesh;
  void console(char* cmd, char* reply) { handleCommand(nullptr, 0, cmd, reply); }
  void onSensorDataRead() override {}
  int querySeriesData(uint32_t, uint32_t, MinMaxAvg[], int) override { return 0; }
};

#include "CliReplyRoute.h"
