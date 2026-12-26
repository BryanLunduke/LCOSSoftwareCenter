// SPDX-License-Identifier: GPL-3.0-or-later
//
// Checks the privileged helper can make on its own: catalog ids, package
// names, https URLs, keyring paths, deb822 source text, and whether an
// apt removal simulation is safe to carry out.

#pragma once

#include "catalog.hpp"

#include <map>
#include <string>
#include <vector>

namespace lcos {
namespace sc {

constexpr const char* kCacheDir = "/var/cache/lcos-software-center";

bool valid_app_id(const std::string& id);
bool valid_package_name(const std::string& name);
bool valid_https_url(const std::string& url);
bool valid_keyring_path(const std::string& path);
bool valid_sources_path(const std::string& path);
bool valid_cache_deb_path(const std::string& path, const std::string& app_id);
std::string cache_deb_path(const std::string& app_id);

// Flat apt repos put the index under Suites ending in '/' and omit Components.
bool repo_is_flat(const Repo& repo);
// Empty when a repository field is not safe to write into a sources file.
std::string deb822_sources(const Repo& repo);

struct PackageFact {
  bool known = false;
  bool essential = false;
  bool protected_flag = false;
  std::string priority;
};

// Package names apt-get -s lists under "will be REMOVED".
std::vector<std::string> parse_removed_packages(const std::string& apt_output);

// Lines from:
//   dpkg-query -W -f='${Package}\t${Essential}\t${Priority}\t${Protected}\n'
std::map<std::string, PackageFact> parse_dpkg_facts(const std::string& text);

// Empty when the removal is allowed. Otherwise one sentence for a dialog.
std::string removal_refusal(const std::vector<std::string>& removed,
                            const std::map<std::string, PackageFact>& facts);

enum class HelperLineKind { Step, Progress, Log, Error, Ok, Phase, Rate };

struct HelperLine {
  HelperLineKind kind = HelperLineKind::Log;
  int step = 0;
  int total = 0;
  double progress = 0;
  double rate_bps = 0;
  int eta_sec = -1;
  std::string text;
};

HelperLine parse_helper_line(const std::string& line);

// Decimal with a '.' separator. "0,5" is rejected so a comma locale cannot
// turn a progress fraction into the wrong value.
bool parse_c_double(const std::string& text, double* out);

// The installed catalog, and only that file. A build-tree path is rejected
// even when the metadata below would otherwise pass.
bool catalog_path_is_system(const std::string& path);
// Root-owned regular file, not a symlink, not writable by group or other.
bool catalog_metadata_trusted(const std::string& path, bool symlink, bool regular, unsigned uid,
                              unsigned mode, std::string* error);
// Same ownership rule for a directory on the path to the catalog.
bool directory_metadata_trusted(bool symlink, bool is_dir, unsigned uid, unsigned mode);

struct AptSizeSummary {
  bool have_download = false;
  bool have_disk = false;
  bool disk_freed = false;
  long long download_bytes = 0;
  long long disk_bytes = 0;
};

// "Need to get …" and "After this operation …" from apt-get -s.
AptSizeSummary parse_apt_size_summary(const std::string& apt_output);
// Package names under one of apt's "The following … will be …" headings.
std::vector<std::string> parse_apt_package_list(const std::string& apt_output, const std::string& heading);

// Empty when the log has no fetch failure. Otherwise a sentence for a dialog.
std::string repository_fetch_error(const std::string& apt_output);

// Removes the base distribution's codename from text that is shown to the
// user (apt output in the log and in error details). "excalibur-backports"
// becomes "backports", "excalibur-security" becomes "security", and a bare
// "excalibur" becomes "release". Matching ignores case. URLs, hosts and the
// rest of the message are kept, so the details stay useful.
std::string hide_base_codename(const std::string& text);

bool host_is_or_subdomain(const std::string& host, const std::string& parent);
// Hosts allowed when fetching a vendor-repo signing key. packagecloud.io keys
// may redirect to CloudFront; every other vendor key stays on its own host.
std::vector<std::string> vendor_key_download_hosts(const std::string& key_url);
// https only, no userinfo, port 443 or omitted, host matches one parent.
bool url_host_allowed(const std::string& url, const std::vector<std::string>& parents);

bool valve_fingerprint_trusted(const std::string& fingerprint);
// Fingerprints from gpgv --status-fd VALIDSIG lines.
std::vector<std::string> gpg_validsig_fingerprints(const std::string& status);
// SHA256 of one path listed in a signed InRelease.
bool inrelease_sha256(const std::string& inrelease, const std::string& relative_path, std::string* hex,
                      long long* size);
// SHA256, size and pool filename of one binary package in a Packages file.
bool packages_record(const std::string& packages_text, const std::string& package, std::string* sha256,
                     long long* size, std::string* filename, std::string* maintainer,
                     std::string* architecture);

bool deb_control_ok(const std::string& package, const std::string& maintainer,
                    const std::string& architecture, const std::vector<std::string>& expected_packages,
                    const std::string& maintainer_substring, std::string* error);

// Preferences that let only the named packages come from origin/codename.
std::string apt_pin_text(const std::string& origin, const std::string& codename,
                         const std::vector<std::string>& packages);
std::string preferences_path_for(const std::string& repo_id);
bool valid_preferences_path(const std::string& path);
bool valid_apt_list_path(const std::string& path);

// True for an ASCII-armored OpenPGP key or a binary OpenPGP key. HTML and
// plain error pages are rejected even when a binary key happens to contain '<'.
bool looks_like_key_bytes(const std::string& bytes);
bool looks_like_key_file(const std::string& path);

// Truncates text to at most max_bytes without splitting a multi-byte UTF-8
// character, appending suffix when truncation occurs.
std::string truncate_utf8(const std::string& text, size_t max_bytes,
                          const std::string& suffix = "…");

// Tracks vendor repository files newly created during a plan so they can be
// rolled back if a subsequent step fails or is cancelled before package
// installation begins. Pre-existing files are never unlinked.
class VendorFileRollback {
 public:
  // Returns true if path did not exist before writing.
  bool note_before_write(const std::string& path);
  // Records path as newly created if note_before_write() saw it absent.
  void commit_created(const std::string& path, bool was_absent);
  // Disarms rollback once package installation starts.
  void disarm();
  // Unlinks newly created regular files in reverse order. Returns paths removed.
  std::vector<std::string> rollback();
  bool armed() const { return armed_; }

 private:
  bool armed_ = true;
  std::vector<std::string> created_;
};

}  // namespace sc
}  // namespace lcos
