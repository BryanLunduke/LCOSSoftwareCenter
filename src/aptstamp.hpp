// SPDX-License-Identifier: GPL-3.0-or-later
//
// Package-list and dpkg status timestamps. The window keys its apt result
// cache on these, and the helper skips apt-get update when the lists are
// still fresh.

#pragma once

#include <string>

namespace lcos {
namespace sc {

struct AptStamp {
  long long lists_mtime_ns = 0;
  long long status_mtime_ns = 0;
  bool operator==(const AptStamp& other) const {
    return lists_mtime_ns == other.lists_mtime_ns && status_mtime_ns == other.status_mtime_ns;
  }
  bool operator!=(const AptStamp& other) const { return !(*this == other); }
};

// Newest mtime among the lists directory and the files in it, plus the
// dpkg status file. Missing paths read as 0.
AptStamp read_apt_stamp(const std::string& lists_dir = "/var/lib/apt/lists",
                        const std::string& status_path = "/var/lib/dpkg/status");

// True when a successful apt-get update stamp is no older than max_age_sec
// and the lists directory still has files. A missing stamp is not fresh.
// now_sec < 0 uses the current time.
bool apt_lists_are_fresh(int max_age_sec = 3600, const std::string& lists_dir = "/var/lib/apt/lists",
                         long long now_sec = -1,
                         const std::string& stamp_path = "/var/cache/lcos-software-center/lists-updated");
// Records a successful package-list refresh. Creates the cache directory.
bool write_apt_lists_stamp(
    const std::string& stamp_path = "/var/cache/lcos-software-center/lists-updated");

// Newest regular-file mtime in lists_dir, or the directory mtime when the
// directory has no files. 0 when the directory cannot be read.
long long apt_lists_mtime_sec(const std::string& lists_dir = "/var/lib/apt/lists");

}  // namespace sc
}  // namespace lcos
