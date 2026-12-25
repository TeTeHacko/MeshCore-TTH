#pragma once

// An empty file system: MyMesh.cpp names these in the rescue console, the
// contacts go through the DataStore, which the test replaces.

#include <Stream.h>

namespace Adafruit_LittleFS_Namespace {

class File : public Stream {
public:
  explicit operator bool() const { return false; }
  File openNextFile() { return File(); }
  bool isDirectory() const { return false; }
  const char* name() const { return ""; }
  uint32_t size() const { return 0; }
  int read() override { return -1; }
  int read(uint8_t*, size_t) { return 0; }
  void close() { }
};

}  // namespace Adafruit_LittleFS_Namespace

class Adafruit_LittleFS {
public:
  Adafruit_LittleFS_Namespace::File open(const char*, uint8_t = 0) { return Adafruit_LittleFS_Namespace::File(); }
  bool mkdir(const char*) { return true; }
};
