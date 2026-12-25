// SPDX-License-Identifier: GPL-3.0-or-later

#include "aptstamp.hpp"

#include <cstdio>
#include <ctime>
#include <dirent.h>
#include <fcntl.h>
#include <sys/stat.h>
#include <sys/types.h>
#include <unistd.h>

namespace lcos {
namespace sc {
namespace {

long long stat_mtime_ns(const std::string& path) {
  struct stat st;
  if (::stat(path.c_str(), &st) != 0) {
    return 0;
  }
  return static_cast<long long>(st.st_mtim.tv_sec) * 1000000000LL +
         static_cast<long long>(st.st_mtim.tv_nsec);
}

long long newest_lists_mtime_ns(const std::string& lists_dir) {
  long long newest = stat_mtime_ns(lists_dir);
  DIR* dir = ::opendir(lists_dir.c_str());
  if (dir == nullptr) {
    return newest;
  }
  while (dirent* ent = ::readdir(dir)) {
    if (ent->d_name[0] == '.') {
      continue;
    }
    const std::string path = lists_dir + "/" + ent->d_name;
    struct stat st;
    if (::stat(path.c_str(), &st) != 0) {
      continue;
    }
    if (!S_ISREG(st.st_mode) && !S_ISDIR(st.st_mode)) {
      continue;
    }
    const long long mtime = static_cast<long long>(st.st_mtim.tv_sec) * 1000000000LL +
                            static_cast<long long>(st.st_mtim.tv_nsec);
    if (mtime > newest) {
      newest = mtime;
    }
  }
  ::closedir(dir);
  return newest;
}

}  // namespace

AptStamp read_apt_stamp(const std::string& lists_dir, const std::string& status_path) {
  AptStamp stamp;
  stamp.lists_mtime_ns = newest_lists_mtime_ns(lists_dir);
  stamp.status_mtime_ns = stat_mtime_ns(status_path);
  return stamp;
}

long long apt_lists_mtime_sec(const std::string& lists_dir) {
  const long long ns = newest_lists_mtime_ns(lists_dir);
  return ns <= 0 ? 0 : ns / 1000000000LL;
}

bool apt_lists_are_fresh(int max_age_sec, const std::string& lists_dir, long long now_sec,
                         const std::string& stamp_path) {
  if (max_age_sec < 0) {
    return false;
  }
  DIR* dir = ::opendir(lists_dir.c_str());
  if (dir == nullptr) {
    return false;
  }
  bool any_file = false;
  while (dirent* ent = ::readdir(dir)) {
    if (ent->d_name[0] == '.') {
      continue;
    }
    const std::string path = lists_dir + "/" + ent->d_name;
    struct stat st;
    if (::stat(path.c_str(), &st) == 0 && S_ISREG(st.st_mode)) {
      any_file = true;
      break;
    }
  }
  ::closedir(dir);
  if (!any_file) {
    return false;
  }
  const long long stamp_ns = stat_mtime_ns(stamp_path);
  if (stamp_ns <= 0) {
    return false;
  }
  const long long mtime = stamp_ns / 1000000000LL;
  if (now_sec < 0) {
    now_sec = static_cast<long long>(std::time(nullptr));
  }
  if (now_sec < mtime) {
    return true;
  }
  return (now_sec - mtime) <= max_age_sec;
}

bool write_apt_lists_stamp(const std::string& stamp_path) {
  const auto slash = stamp_path.rfind('/');
  if (slash == std::string::npos || slash == 0) {
    return false;
  }
  const std::string dir = stamp_path.substr(0, slash);
  ::mkdir(dir.c_str(), 0755);
  const std::string tmp_path = stamp_path + ".tmp." + std::to_string(::getpid());
  ::unlink(tmp_path.c_str());
  const int fd =
      ::open(tmp_path.c_str(), O_CREAT | O_EXCL | O_WRONLY | O_NOFOLLOW | O_CLOEXEC, 0644);
  if (fd < 0) {
    return false;
  }
  constexpr char kData[] = "ok\n";
  const ssize_t n = ::write(fd, kData, sizeof(kData) - 1);
  const bool closed = ::close(fd) == 0;
  if (n != static_cast<ssize_t>(sizeof(kData) - 1) || !closed) {
    ::unlink(tmp_path.c_str());
    return false;
  }
  if (::rename(tmp_path.c_str(), stamp_path.c_str()) != 0) {
    ::unlink(tmp_path.c_str());
    return false;
  }
  return true;
}

}  // namespace sc
}  // namespace lcos
