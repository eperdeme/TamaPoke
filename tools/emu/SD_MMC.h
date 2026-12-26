// Minimal POSIX stand-in for ESP32 Arduino's SD_MMC.h so the host emulator
// compiles and drives the real sdmon.cpp command parser and sprite loaders.
#pragma once
#include "FS.h"
#include <cerrno>
#include <string>
#include <sys/stat.h>
#include <unistd.h>

#ifndef SPRITE_DIR
#define SPRITE_DIR "../sdcard/mons"
#endif

inline std::string &emuSdMonsDir() {
  static std::string d = SPRITE_DIR;
  return d;
}

inline std::string &emuSdRootDir() {
  static std::string d = std::string(SPRITE_DIR) + "/..";
  return d;
}

inline bool &emuSdMountable() {
  static bool m = true;
  return m;
}

inline bool emuEnsureDir(const std::string &path) {
  if (path.empty()) return false;
  struct stat sb;
  if (::stat(path.c_str(), &sb) == 0) return S_ISDIR(sb.st_mode);
  size_t pos = 0;
  if (path[0] == '/') pos = 1;
  while (pos <= path.size()) {
    size_t slash = path.find('/', pos);
    std::string sub = (slash == std::string::npos) ? path : path.substr(0, slash);
    if (!sub.empty()) {
      if (::mkdir(sub.c_str(), 0755) != 0 && errno != EEXIST) return false;
    }
    if (slash == std::string::npos) break;
    pos = slash + 1;
  }
  return ::stat(path.c_str(), &sb) == 0 && S_ISDIR(sb.st_mode);
}

inline std::string emuResolveSdPath(const char *vpath) {
  if (!vpath) return "";
  std::string rel = vpath;
  while (!rel.empty() && rel.front() == '/') rel.erase(rel.begin());
  if (rel.empty()) return emuSdRootDir();

  // Reject any parent-directory traversal component.
  size_t start = 0;
  while (start <= rel.size()) {
    size_t slash = rel.find('/', start);
    std::string seg = (slash == std::string::npos) ? rel.substr(start) : rel.substr(start, slash - start);
    if (seg == "..") return "";
    if (slash == std::string::npos) break;
    start = slash + 1;
  }

  if (rel == "mons") return emuSdMonsDir();
  if (rel.rfind("mons/", 0) == 0) return emuSdMonsDir() + "/" + rel.substr(5);
  return emuSdRootDir() + "/" + rel;
}

class EmuSDMMC {
  bool mounted = false;

public:
  void setPins(int, int, int) {}

  bool begin(const char * = "/sdcard", bool = true, bool formatIfUnreadable = false) {
    if (!emuSdMountable()) {
      if (!formatIfUnreadable) {
        mounted = false;
        return false;
      }
      emuSdMountable() = true;
      if (!emuEnsureDir(emuSdRootDir()) ||
          !emuEnsureDir(emuSdMonsDir()) ||
          !emuEnsureDir(emuSdRootDir() + "/cries")) {
        mounted = false;
        return false;
      }
    }
    mounted = true;
    return true;
  }

  void end() { mounted = false; }

  uint64_t cardSize() const { return 1024ULL * 1024ULL * 1024ULL; }  // 1 GiB virtual card

  bool mkdir(const char *path) {
    std::string hp = emuResolveSdPath(path);
    return !hp.empty() && emuEnsureDir(hp);
  }
  bool mkdir(const String &path) { return mkdir(path.c_str()); }

  bool exists(const char *path) {
    std::string hp = emuResolveSdPath(path);
    if (hp.empty()) return false;
    struct stat sb;
    return ::stat(hp.c_str(), &sb) == 0;
  }
  bool exists(const String &path) { return exists(path.c_str()); }

  bool remove(const char *path) {
    std::string hp = emuResolveSdPath(path);
    if (hp.empty()) return false;
    return ::unlink(hp.c_str()) == 0;
  }
  bool remove(const String &path) { return remove(path.c_str()); }

  File open(const char *path, const char *mode = FILE_READ) {
    (void)mounted;
    std::string hp = emuResolveSdPath(path);
    if (hp.empty()) return File();
    return File::openPath(hp, mode);
  }
  File open(const String &path, const char *mode = FILE_READ) {
    return open(path.c_str(), mode);
  }
};

inline EmuSDMMC SD_MMC;
