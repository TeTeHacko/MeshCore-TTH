#include "NodeHost.h"
#include "../../examples/simple_room_server/MyMesh.cpp"
#include "NodeHostImpl.h"

struct Node : public MyMesh {
  using MyMesh::MyMesh;
  void console(char* cmd, char* reply) { handleCommand(0, cmd, reply); }
};

#include "CliReplyRoute.h"
