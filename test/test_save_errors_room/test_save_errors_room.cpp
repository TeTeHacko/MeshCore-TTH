#define HOST_REAL_COMMONCLI
#define HOST_OWN_MAINT
#include "NodeHost.h"
#include "../../examples/simple_room_server/MyMesh.cpp"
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
bool maintHandleCommand(uint32_t, const char* command, char* reply) { return hostSilence(command, reply); }

struct Node : public MyMesh {
  template <typename... A> Node(A&&... a) : MyMesh(a...) { host_node = this; }
  void console(char* cmd, char* reply) { handleCommand(0, cmd, reply); }
};

#include "SaveErrors.h"
