// Minimal POSIX stand-in for Arduino's FS.h so the host emulator compiles the
// real sdmon.cpp (PUT, SUM, PACKS, PACK BEGIN/COMMIT, SD MOUNT [FORMAT], LS).
#pragma once
#include "Arduino.h"
#include <cstdio>
#include <cstdint>
#include <cstring>
#include <dirent.h>
#include <memory>
#include <string>
#include <sys/stat.h>

#define FILE_READ "rb"
#define FILE_WRITE "wb"

namespace emu_fs {

inline std::string baseNameOf(const std::string &path) {
  size_t slash = path.find_last_of('/');
  return slash == std::string::npos ? path : path.substr(slash + 1);
}

inline std::string joinPath(const std::string &dir, const std::string &name) {
  if (dir.empty()) return name;
  if (dir.back() == '/') return dir + name;
  return dir + "/" + name;
}

}  // namespace emu_fs

class File {
  struct State {
    FILE *fp = nullptr;
    DIR *dp = nullptr;
    std::string fullPath;
    std::string dispName;
    bool isDir = false;
    bool closed = false;

    ~State() { close(); }
    void close() {
      if (closed) return;
      closed = true;
      if (fp) {
        fflush(fp);
        fclose(fp);
        fp = nullptr;
      }
      if (dp) {
        closedir(dp);
        dp = nullptr;
      }
    }
  };

  std::shared_ptr<State> st;

public:
  File() = default;

  static File openPath(const std::string &hostPath, const char *mode) {
    File f;
    if (hostPath.empty()) return f;
    struct stat sb;
    if (mode && strchr(mode, 'r') && !strchr(mode, 'w') && !strchr(mode, '+')) {
      if (::stat(hostPath.c_str(), &sb) != 0) return f;
      if (S_ISDIR(sb.st_mode)) {
        DIR *dp = ::opendir(hostPath.c_str());
        if (!dp) return f;
        f.st = std::make_shared<State>();
        f.st->dp = dp;
        f.st->fullPath = hostPath;
        f.st->dispName = emu_fs::baseNameOf(hostPath);
        f.st->isDir = true;
        return f;
      }
      FILE *fp = ::fopen(hostPath.c_str(), "rb");
      if (!fp) return f;
      f.st = std::make_shared<State>();
      f.st->fp = fp;
      f.st->fullPath = hostPath;
      f.st->dispName = emu_fs::baseNameOf(hostPath);
      f.st->isDir = false;
      return f;
    }
    const char *m = (mode && mode[0]) ? mode : "wb";
    FILE *fp = ::fopen(hostPath.c_str(), m);
    if (!fp) return f;
    f.st = std::make_shared<State>();
    f.st->fp = fp;
    f.st->fullPath = hostPath;
    f.st->dispName = emu_fs::baseNameOf(hostPath);
    f.st->isDir = false;
    return f;
  }

  operator bool() const { return st && !st->closed && (st->fp || st->dp); }

  bool isDirectory() const { return st && !st->closed && st->isDir; }

  const char *name() const { return st ? st->dispName.c_str() : ""; }

  uint32_t size() const {
    if (!st || st->closed || !st->fp) return 0;
    struct stat sb;
    if (::fstat(::fileno(st->fp), &sb) != 0 || sb.st_size < 0) return 0;
    return (uint32_t)sb.st_size;
  }

  size_t read(uint8_t *buf, size_t n) {
    if (!st || st->closed || !st->fp || !buf || !n) return 0;
    return ::fread(buf, 1, n, st->fp);
  }

  size_t write(const uint8_t *buf, size_t n) {
    if (!st || st->closed || !st->fp || !buf || !n) return 0;
    return ::fwrite(buf, 1, n, st->fp);
  }

  void flush() {
    if (st && !st->closed && st->fp) ::fflush(st->fp);
  }

  void close() {
    if (st) st->close();
  }

  File openNextFile() {
    if (!st || st->closed || !st->dp) return File();
    for (;;) {
      struct dirent *ent = ::readdir(st->dp);
      if (!ent) return File();
      if (!strcmp(ent->d_name, ".") || !strcmp(ent->d_name, "..")) continue;
      std::string child = emu_fs::joinPath(st->fullPath, ent->d_name);
      File next = openPath(child, FILE_READ);
      if (next) return next;
    }
  }
};
