// SPDX-License-Identifier: GPL-3.0-or-later
//
// Candidate version and sizes from the local apt cache. Used as display
// data when dpkg does not already have the package. Catalog numbers remain
// the fallback when apt does not know the name (an LCOS package on a
// machine that does not have the LCOS archive, for example).

#pragma once

#include <string>
#include <vector>

namespace lcos {
namespace sc {

struct Candidate {
  bool known = false;
  std::string version;
  long installed_kb = 0;
  long download_bytes = 0;
};

Candidate apt_candidate(const std::vector<std::string>& packages);

// Download and installed size of an install, including dependencies.
// Comes from apt-get -s (the summary lines, or the package set it would
// install). known is false when apt cannot say.
struct TransactionSize {
  bool known = false;
  long long download_bytes = 0;
  long long disk_bytes = 0;
  bool disk_freed = false;
  std::vector<std::string> removed;
};

TransactionSize simulate_install_size(const std::vector<std::string>& packages);
// Packages a later autoremove would remove, beyond the named ones.
std::vector<std::string> simulate_autoremove_extras(const std::vector<std::string>& packages);
// Empty when dpkg is consistent. Otherwise the audit text.
std::string dpkg_audit_text();

}  // namespace sc
}  // namespace lcos
