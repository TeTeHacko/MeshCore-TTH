#pragma once

// In-memory stand-in for the nRF52 LittleFS, enough for ClientACL: whole-file
// write, read, exists, remove. Tests reach into `files` to tear or drop a write.

#include <algorithm>
#include <cstdint>
#include <cstring>
#include <map>
#include <string>
#include "Stream.h"

#define FILE_O_READ  0
#define FILE_O_WRITE 1

namespace Adafruit_LittleFS_Namespace {

class File : public Stream {   // as on the device: the serializers take a Stream&
  std::map<std::string, std::string>* _files = nullptr;
  std::string _name;
  size_t _pos = 0;
  bool _write = false;
  size_t _short_write = 0;

public:
  File() = default;
  File(std::map<std::string, std::string>* files, const std::string& name, bool write, size_t short_write = 0)
      : _files(files), _name(name), _write(write), _short_write(short_write) {
    if (write) (*_files)[name] = "";
  }
  explicit operator bool() const { return _files != nullptr; }
  int read(uint8_t* buf, size_t len) {
    const std::string& d = (*_files)[_name];
    size_t n = std::min(len, d.size() - std::min(_pos, d.size()));
    std::memcpy(buf, d.data() + _pos, n);
    _pos += n;
    return (int)n;
  }
  size_t write(uint8_t c) override { return write(&c, 1); }
  size_t write(const uint8_t* buf, size_t len) override {
    size_t n = (_short_write > 0 && _short_write < len) ? _short_write : len;
    (*_files)[_name].append((const char*)buf, n);
    return n;
  }
  int read() override {
    uint8_t c;
    return read(&c, 1) == 1 ? c : -1;
  }
  int available() override {
    auto it = _files->find(_name);
    size_t sz = it == _files->end() ? 0 : it->second.size();
    return (int)(sz - std::min(_pos, sz));
  }
  // Text output (packet logs of the node roles): accepted, not kept.
  template <typename T> size_t print(T) { return 0; }
  size_t printf(const char*, ...) { return 0; }
  uint32_t position() { return size(); }   // whole-file writes only
  uint32_t size() { return (uint32_t)(*_files)[_name].size(); }
  void close() {}
};

}  // namespace Adafruit_LittleFS_Namespace

class Adafruit_LittleFS {
public:
  std::map<std::string, std::string> files;
  int writes = 0;
  bool fail_next_write_open = false;
  size_t short_next_write = 0;
  bool fail_writes = false;   // every open for writing fails until cleared

  bool exists(const char* name) { return files.count(name) > 0; }
  bool remove(const char* name) { return files.erase(name) > 0; }
  bool mkdir(const char*) { return true; }
  bool format() { files.clear(); return true; }
  bool rename(const char* from, const char* to) {
    auto f = files.find(from);
    if (f == files.end()) return false;
    files[to] = f->second;
    files.erase(f);
    return true;
  }
  Adafruit_LittleFS_Namespace::File open(const char* name, uint8_t mode = FILE_O_READ) {
    if (mode == FILE_O_WRITE) {
      if (fail_writes) return Adafruit_LittleFS_Namespace::File();
      if (fail_next_write_open) {
        fail_next_write_open = false;
        return Adafruit_LittleFS_Namespace::File();
      }
      writes++;
      size_t sw = short_next_write;
      short_next_write = 0;
      return Adafruit_LittleFS_Namespace::File(&files, name, true, sw);
    }
    if (!exists(name)) return Adafruit_LittleFS_Namespace::File();
    return Adafruit_LittleFS_Namespace::File(&files, name, false);
  }
};
