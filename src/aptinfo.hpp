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

}  // namespace sc
}  // namespace lcos
