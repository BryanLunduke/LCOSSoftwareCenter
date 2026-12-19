// SPDX-License-Identifier: GPL-3.0-or-later

#include "aptstamp.hpp"

#include <ctime>
#include <dirent.h>
#include <sys/stat.h>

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

bool apt_lists_are_fresh(int max_age_sec, const std::string& lists_dir, long long now_sec) {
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
  const long long mtime = apt_lists_mtime_sec(lists_dir);
  if (mtime <= 0) {
    return false;
  }
  if (now_sec < 0) {
    now_sec = static_cast<long long>(std::time(nullptr));
  }
  if (now_sec < mtime) {
    return true;
  }
  return (now_sec - mtime) <= max_age_sec;
}

}  // namespace sc
}  // namespace lcos
