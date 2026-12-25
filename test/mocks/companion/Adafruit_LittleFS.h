#pragma once

// An in-memory LittleFS for the companion: what a handle writes is seen by the
// others after close(), and `rewrites` counts what wears the flash. LittleFS
// copies the rest of a file after every change in the middle of it, that is when
// the writing is interrupted by a seek, a read or the close.

#include <map>
#include <string>

#include <Stream.h>

#define FILE_O_READ  0
#define FILE_O_WRITE 1

typedef uint32_t lfs_block_t;
typedef uint32_t lfs_size_t;
typedef int32_t lfs_ssize_t;
#define LFS_ERR_CORRUPT (-52)
struct lfs_config { lfs_size_t block_size, block_count; };
struct lfs_t { const lfs_config* cfg; };
inline int lfs_traverse(lfs_t*, int (*)(void*, lfs_block_t), void*) { return 0; }

struct MockFile {
  std::string data;
  int rewrites = 0;
};

namespace Adafruit_LittleFS_Namespace {

class File : public Stream {
  MockFile* _file = nullptr;
  std::string _data;
  size_t _pos = 0;
  bool _write = false, _writing = false, _changed = false;

  void flushed() {
    if (_writing) _file->rewrites++;
    _writing = false;
  }

public:
  File() = default;
  File(MockFile* file, bool write) : _file(file), _data(file->data), _pos(write ? _data.size() : 0), _write(write) { }
  explicit operator bool() const { return _file != nullptr; }
  File openNextFile() { return File(); }
  bool isDirectory() const { return false; }
  const char* name() const { return ""; }
  uint32_t size() const { return _data.size(); }
  void seek(uint32_t pos) {
    flushed();
    _pos = pos;
  }
  int read() override {
    uint8_t c;
    return read(&c, 1) == 1 ? c : -1;
  }
  int read(uint8_t* buf, size_t len) {
    flushed();
    size_t n = _pos < _data.size() ? std::min(len, _data.size() - _pos) : 0;
    memcpy(buf, _data.data() + _pos, n);
    _pos += n;
    return n;
  }
  using Stream::write;
  size_t write(const uint8_t* buf, size_t len) {
    if (!_write) return 0;
    if (_data.size() < _pos + len) _data.resize(_pos + len);
    memcpy(&_data[_pos], buf, len);
    _pos += len;
    _writing = _changed = true;
    return len;
  }
  void close() {
    if (!_file) return;
    flushed();
    if (_changed) _file->data = _data;
    _file = nullptr;
  }
};

}  // namespace Adafruit_LittleFS_Namespace

class Adafruit_LittleFS {
  lfs_config _cfg{128, 800};
  lfs_t _lfs{&_cfg};

public:
  std::map<std::string, MockFile> files;

  Adafruit_LittleFS_Namespace::File open(const char* path, uint8_t mode = FILE_O_READ) {
    if (mode == FILE_O_READ && !exists(path)) return Adafruit_LittleFS_Namespace::File();
    return Adafruit_LittleFS_Namespace::File(&files[path], mode == FILE_O_WRITE);
  }
  bool exists(const char* path) { return files.count(path) > 0; }
  bool remove(const char* path) { return files.erase(path) > 0; }
  bool mkdir(const char*) { return true; }
  bool format() {
    files.clear();
    return true;
  }
  lfs_t* _getFS() { return &_lfs; }
  void _lockFS() { }
  void _unlockFS() { }
};
