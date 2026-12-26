// SPDX-License-Identifier: GPL-3.0-or-later

#include "safety.hpp"

#include <algorithm>
#include <cctype>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <set>
#include <sstream>

#include <cerrno>
#include <fcntl.h>
#include <sys/stat.h>
#include <unistd.h>

namespace lcos {
namespace sc {
namespace {

std::string lower_copy(std::string text) {
  for (char& c : text) {
    c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
  }
  return text;
}

bool token_chars(const std::string& text, bool allow_plus) {
  if (text.empty() || text.size() > 128) {
    return false;
  }
  const unsigned char first = static_cast<unsigned char>(text[0]);
  if (!std::islower(first) && !std::isdigit(first)) {
    return false;
  }
  for (unsigned char c : text) {
    if (std::islower(c) || std::isdigit(c) || c == '.' || c == '-') {
      continue;
    }
    if (allow_plus && c == '+') {
      continue;
    }
    return false;
  }
  return true;
}

std::string strip_arch(std::string name) {
  while (!name.empty() && name.back() == '*') {
    name.pop_back();
  }
  const auto colon = name.find(':');
  if (colon != std::string::npos) {
    name = name.substr(0, colon);
  }
  return name;
}

}  // namespace

bool valid_app_id(const std::string& id) { return token_chars(id, false); }

bool valid_package_name(const std::string& name) { return token_chars(name, true); }

bool valid_https_url(const std::string& url) {
  if (url.rfind("https://", 0) != 0 || url.size() < 12 || url.size() > 512) {
    return false;
  }
  // '&' is allowed so signed CDN redirects (Slack/packagecloud) can be followed.
  if (url.find_first_of(" \t\r\n'\"`$|;<>\\") != std::string::npos) {
    return false;
  }
  const std::string rest = url.substr(8);
  if (rest.empty() || rest[0] == '/' || rest[0] == '.') {
    return false;
  }
  if (rest.find('@') != std::string::npos) {
    return false;
  }
  const auto slash = rest.find('/');
  const std::string host = rest.substr(0, slash);
  if (host.empty() || host.find("..") != std::string::npos) {
    return false;
  }
  return true;
}

bool valid_keyring_path(const std::string& path) {
  const std::string prefix = "/usr/share/keyrings/";
  if (path.rfind(prefix, 0) != 0) {
    return false;
  }
  const std::string name = path.substr(prefix.size());
  if (name.empty() || name.size() > 128 || name.find('/') != std::string::npos ||
      name.find("..") != std::string::npos) {
    return false;
  }
  for (unsigned char c : name) {
    if (!(std::isalnum(c) || c == '.' || c == '_' || c == '+' || c == '-')) {
      return false;
    }
  }
  return true;
}

bool valid_sources_path(const std::string& path) {
  const std::string prefix = "/etc/apt/sources.list.d/";
  if (path.rfind(prefix, 0) != 0) {
    return false;
  }
  const std::string name = path.substr(prefix.size());
  const std::string suffix = ".sources";
  if (name.size() <= suffix.size() || name.size() > 160 || name.find('/') != std::string::npos ||
      name.find("..") != std::string::npos) {
    return false;
  }
  if (name.compare(name.size() - suffix.size(), suffix.size(), suffix) != 0) {
    return false;
  }
  const std::string base = name.substr(0, name.size() - suffix.size());
  if (base.empty() || base[0] == '.') {
    return false;
  }
  for (unsigned char c : base) {
    if (!(std::isalnum(c) || c == '.' || c == '_' || c == '-' || c == '+')) {
      return false;
    }
  }
  return true;
}

std::string cache_deb_path(const std::string& app_id) {
  return std::string(kCacheDir) + "/" + app_id + ".deb";
}

bool valid_cache_deb_path(const std::string& path, const std::string& app_id) {
  return valid_app_id(app_id) && path == cache_deb_path(app_id);
}

bool repo_is_flat(const Repo& repo) {
  return !repo.suites.empty() && repo.suites.back() == '/' && repo.components.empty();
}

std::string deb822_sources(const Repo& repo) {
  if (!valid_https_url(repo.uris) || !valid_keyring_path(repo.signed_by)) {
    return {};
  }
  auto field_ok = [](const std::string& text) {
    if (text.empty() || text.size() > 200) {
      return false;
    }
    for (unsigned char c : text) {
      if (std::isalnum(c) || c == ' ' || c == '.' || c == '-' || c == '_' || c == '+' || c == '/' ||
          c == ',') {
        continue;
      }
      return false;
    }
    return true;
  };
  const bool flat = repo_is_flat(repo);
  if (!field_ok(repo.suites) || !field_ok(repo.architectures)) {
    return {};
  }
  if (!flat && !field_ok(repo.components)) {
    return {};
  }
  std::string out;
  out += "Types: deb\n";
  out += "URIs: " + repo.uris + "\n";
  out += "Suites: " + repo.suites + "\n";
  if (!flat) {
    out += "Components: " + repo.components + "\n";
  }
  out += "Architectures: " + repo.architectures + "\n";
  out += "Signed-By: " + repo.signed_by + "\n";
  return out;
}

std::vector<std::string> parse_removed_packages(const std::string& apt_output) {
  std::set<std::string> found;
  bool in_list = false;
  std::istringstream in(apt_output);
  std::string line;
  auto take = [&](std::string name) {
    name = strip_arch(std::move(name));
    if (valid_package_name(name)) {
      found.insert(name);
    }
  };
  while (std::getline(in, line)) {
    if (!line.empty() && line.back() == '\r') {
      line.pop_back();
    }
    if (line.find("will be REMOVED:") != std::string::npos) {
      in_list = true;
      continue;
    }
    if (in_list) {
      if (line.empty() || line[0] != ' ') {
        in_list = false;
      } else {
        std::istringstream row(line);
        std::string tok;
        while (row >> tok) {
          take(tok);
        }
        continue;
      }
    }
    if (line.rfind("Remv ", 0) == 0) {
      std::string tok = line.substr(5);
      const auto sp = tok.find(' ');
      if (sp != std::string::npos) {
        tok = tok.substr(0, sp);
      }
      take(tok);
    }
  }
  return std::vector<std::string>(found.begin(), found.end());
}

std::map<std::string, PackageFact> parse_dpkg_facts(const std::string& text) {
  std::map<std::string, PackageFact> out;
  std::istringstream in(text);
  std::string line;
  while (std::getline(in, line)) {
    if (!line.empty() && line.back() == '\r') {
      line.pop_back();
    }
    if (line.empty()) {
      continue;
    }
    std::string name;
    std::string essential;
    std::string priority;
    std::string prot;
    std::stringstream row(line);
    if (!std::getline(row, name, '\t')) {
      continue;
    }
    std::getline(row, essential, '\t');
    std::getline(row, priority, '\t');
    std::getline(row, prot, '\t');
    if (!valid_package_name(name)) {
      continue;
    }
    PackageFact fact;
    fact.known = true;
    fact.essential = essential == "yes";
    fact.protected_flag = prot == "yes";
    fact.priority = lower_copy(priority);
    out[name] = fact;
  }
  return out;
}

std::string removal_refusal(const std::vector<std::string>& removed,
                            const std::map<std::string, PackageFact>& facts) {
  std::vector<std::string> bad;
  for (const auto& name : removed) {
    if (!valid_package_name(name)) {
      bad.push_back(name);
      continue;
    }
    if (protected_packages().count(name) != 0 || name == "lcos-base" || name == "lcos-desktop") {
      bad.push_back(name + " (protected)");
      continue;
    }
    const auto it = facts.find(name);
    if (it == facts.end() || !it->second.known) {
      bad.push_back(name + " (could not be checked)");
      continue;
    }
    if (it->second.essential) {
      bad.push_back(name + " (essential)");
      continue;
    }
    if (it->second.protected_flag) {
      bad.push_back(name + " (protected by dpkg)");
      continue;
    }
    if (it->second.priority == "required" || it->second.priority == "important") {
      bad.push_back(name + " (priority " + it->second.priority + ")");
    }
  }
  if (bad.empty()) {
    return {};
  }
  return "Removing this program would also remove packages the system needs: " + join(bad, ", ") +
         ". Nothing was changed.";
}

HelperLine parse_helper_line(const std::string& raw) {
  std::string line = raw;
  if (!line.empty() && line.back() == '\r') {
    line.pop_back();
  }
  HelperLine event;
  if (line == "OK") {
    event.kind = HelperLineKind::Ok;
    return event;
  }
  if (line.rfind("ERROR ", 0) == 0) {
    event.kind = HelperLineKind::Error;
    event.text = line.substr(6);
    return event;
  }
  if (line.rfind("LOG ", 0) == 0) {
    event.kind = HelperLineKind::Log;
    event.text = line.substr(4);
    return event;
  }
  if (line.rfind("PROGRESS ", 0) == 0) {
    event.kind = HelperLineKind::Progress;
    double value = 0;
    if (!parse_c_double(line.substr(9), &value)) {
      event.progress = 0;
      return event;
    }
    if (value > 1.0) {
      value /= 100.0;
    }
    if (value < 0.0) {
      value = 0.0;
    }
    if (value > 1.0) {
      value = 1.0;
    }
    event.progress = value;
    return event;
  }
  if (line.rfind("PHASE ", 0) == 0) {
    event.kind = HelperLineKind::Phase;
    event.text = line.substr(6);
    return event;
  }
  if (line.rfind("RATE ", 0) == 0) {
    event.kind = HelperLineKind::Rate;
    event.text = line.substr(5);
    double speed = 0;
    int eta = -1;
    if (std::sscanf(event.text.c_str(), "%lf %d", &speed, &eta) >= 1) {
      event.rate_bps = speed;
      event.eta_sec = eta;
    }
    return event;
  }
  if (line.rfind("STEP ", 0) == 0) {
    int n = 0;
    int m = 0;
    const char* rest = line.c_str() + 5;
    if (std::sscanf(rest, "%d/%d", &n, &m) == 2 && n > 0 && m > 0) {
      const char* sp = std::strchr(rest, ' ');
      event.kind = HelperLineKind::Step;
      event.step = n;
      event.total = m;
      event.text = sp != nullptr ? sp + 1 : "";
      return event;
    }
  }
  event.kind = HelperLineKind::Log;
  event.text = line;
  return event;
}

bool parse_c_double(const std::string& text, double* out) {
  if (out == nullptr) {
    return false;
  }
  const char* s = text.c_str();
  while (*s == ' ' || *s == '\t') {
    ++s;
  }
  if (*s == '\0') {
    return false;
  }
  bool negative = false;
  if (*s == '+') {
    ++s;
  } else if (*s == '-') {
    negative = true;
    ++s;
  }
  if (*s != '.' && !std::isdigit(static_cast<unsigned char>(*s))) {
    return false;
  }
  double value = 0;
  bool digit = false;
  while (std::isdigit(static_cast<unsigned char>(*s))) {
    digit = true;
    value = value * 10.0 + (*s - '0');
    ++s;
  }
  if (*s == '.') {
    ++s;
    double place = 0.1;
    while (std::isdigit(static_cast<unsigned char>(*s))) {
      digit = true;
      value += (*s - '0') * place;
      place *= 0.1;
      ++s;
    }
  }
  if (!digit) {
    return false;
  }
  while (*s == ' ' || *s == '\t') {
    ++s;
  }
  if (*s != '\0') {
    return false;
  }
  *out = negative ? -value : value;
  return true;
}

namespace {

bool has_dotdot(const std::string& path) {
  if (path == ".." || path.rfind("../", 0) == 0 || path.find("/../") != std::string::npos) {
    return true;
  }
  return path.size() >= 3 && path.compare(path.size() - 3, 3, "/..") == 0;
}

std::string trim_copy(std::string text) {
  while (!text.empty() && (text.front() == ' ' || text.front() == '\t')) {
    text.erase(text.begin());
  }
  while (!text.empty() && (text.back() == ' ' || text.back() == '\t' || text.back() == '\r')) {
    text.pop_back();
  }
  return text;
}

bool writable_by_others(unsigned mode) {
  // Group or world write. The file type bits sit above the permission mask.
  return (mode & 022u) != 0;
}

bool parse_apt_bytes(const std::string& text, long long* out) {
  std::string compact;
  for (char c : text) {
    if (c != ',') {
      compact.push_back(c);
    }
  }
  compact = trim_copy(compact);
  if (compact.empty()) {
    return false;
  }
  const auto sp = compact.find(' ');
  const std::string number = sp == std::string::npos ? compact : compact.substr(0, sp);
  std::string unit = sp == std::string::npos ? std::string() : trim_copy(compact.substr(sp + 1));
  double value = 0;
  if (!parse_c_double(number, &value) || value < 0) {
    return false;
  }
  long long mul = 1;
  if (unit.empty() || unit == "B") {
    mul = 1;
  } else if (unit == "kB" || unit == "KB") {
    mul = 1000LL;
  } else if (unit == "MB") {
    mul = 1000LL * 1000LL;
  } else if (unit == "GB") {
    mul = 1000LL * 1000LL * 1000LL;
  } else if (unit == "TB") {
    mul = 1000LL * 1000LL * 1000LL * 1000LL;
  } else {
    return false;
  }
  *out = static_cast<long long>(value * static_cast<double>(mul) + 0.5);
  return true;
}

bool safe_pin_token(const std::string& text, bool allow_space) {
  if (text.empty() || text.size() > 80) {
    return false;
  }
  for (unsigned char c : text) {
    if (std::isalnum(c) || c == '.' || c == '-' || c == '_' || c == '+') {
      continue;
    }
    if (allow_space && c == ' ') {
      continue;
    }
    return false;
  }
  return true;
}

}  // namespace

bool catalog_path_is_system(const std::string& path) {
  if (path.rfind("/usr/", 0) != 0 || has_dotdot(path)) {
    return false;
  }
  return path == "/usr/share/lcos-software-center/catalog.ini" ||
         path == "/usr/local/share/lcos-software-center/catalog.ini";
}

bool catalog_metadata_trusted(const std::string& path, bool symlink, bool regular, unsigned uid,
                              unsigned mode, std::string* error) {
  if (!catalog_path_is_system(path)) {
    if (error != nullptr) {
      *error = "The software catalog must be the installed file under /usr.";
    }
    return false;
  }
  if (symlink || !regular) {
    if (error != nullptr) {
      *error = "The software catalog must be a regular file owned by root.";
    }
    return false;
  }
  if (uid != 0 || writable_by_others(mode)) {
    if (error != nullptr) {
      *error = "The software catalog must be owned by root and not writable by other users.";
    }
    return false;
  }
  return true;
}

bool directory_metadata_trusted(bool symlink, bool is_dir, unsigned uid, unsigned mode) {
  return !symlink && is_dir && uid == 0 && !writable_by_others(mode);
}

AptSizeSummary parse_apt_size_summary(const std::string& apt_output) {
  AptSizeSummary summary;
  std::istringstream in(apt_output);
  std::string line;
  while (std::getline(in, line)) {
    if (!line.empty() && line.back() == '\r') {
      line.pop_back();
    }
    const std::string need = "Need to get ";
    if (line.rfind(need, 0) == 0) {
      const auto of = line.find(" of archives");
      if (of == std::string::npos) {
        continue;
      }
      std::string phrase = line.substr(need.size(), of - need.size());
      const auto slash = phrase.find('/');
      if (slash != std::string::npos) {
        phrase = phrase.substr(slash + 1);
      }
      long long bytes = 0;
      if (parse_apt_bytes(phrase, &bytes)) {
        summary.have_download = true;
        summary.download_bytes = bytes;
      }
      continue;
    }
    const std::string after = "After this operation, ";
    if (line.rfind(after, 0) == 0) {
      std::string rest = line.substr(after.size());
      const auto used = rest.find(" of additional disk space");
      const auto used_alt = rest.find(" additional disk space");
      const auto freed = rest.find(" of disk space will be freed");
      const auto freed_alt = rest.find(" disk space will be freed");
      size_t cut = std::string::npos;
      bool is_freed = false;
      if (used != std::string::npos) {
        cut = used;
      } else if (freed != std::string::npos) {
        cut = freed;
        is_freed = true;
      } else if (used_alt != std::string::npos && rest.find("will be used") != std::string::npos) {
        cut = used_alt;
      } else if (freed_alt != std::string::npos) {
        cut = freed_alt;
        is_freed = true;
      }
      if (cut == std::string::npos) {
        continue;
      }
      long long bytes = 0;
      if (parse_apt_bytes(rest.substr(0, cut), &bytes)) {
        summary.have_disk = true;
        summary.disk_freed = is_freed;
        summary.disk_bytes = bytes;
      }
    }
  }
  return summary;
}

std::vector<std::string> parse_apt_package_list(const std::string& apt_output, const std::string& heading) {
  std::set<std::string> found;
  bool in_list = false;
  std::istringstream in(apt_output);
  std::string line;
  while (std::getline(in, line)) {
    if (!line.empty() && line.back() == '\r') {
      line.pop_back();
    }
    if (line.find(heading) != std::string::npos) {
      in_list = true;
      continue;
    }
    if (!in_list) {
      continue;
    }
    if (line.empty() || line[0] != ' ') {
      in_list = false;
      continue;
    }
    std::istringstream row(line);
    std::string tok;
    while (row >> tok) {
      tok = strip_arch(std::move(tok));
      if (valid_package_name(tok)) {
        found.insert(tok);
      }
    }
  }
  return std::vector<std::string>(found.begin(), found.end());
}

std::string repository_fetch_error(const std::string& apt_output) {
  const char* markers[] = {
      "Failed to fetch",
      "Could not resolve",
      "Temporary failure resolving",
      "Temporary failure in name resolution",
      "Network is unreachable",
      "Network unreachable",
      "Connection timed out",
      "Connection refused",
      "Could not connect",
      "No address associated",
      "The name or service is not known",
      "Some index files failed to download",
  };
  std::string specific;
  bool any = false;
  std::istringstream in(apt_output);
  std::string line;
  while (std::getline(in, line)) {
    if (!line.empty() && line.back() == '\r') {
      line.pop_back();
    }
    bool hit = false;
    for (const char* marker : markers) {
      if (line.find(marker) != std::string::npos) {
        hit = true;
        break;
      }
    }
    if (!hit) {
      continue;
    }
    any = true;
    if (line.find("Some index files failed to download") != std::string::npos && !specific.empty()) {
      continue;
    }
    std::string clean = line;
    if (clean.rfind("W: ", 0) == 0 || clean.rfind("E: ", 0) == 0) {
      clean = clean.substr(3);
    }
    if (specific.empty() || line.find("Some index files failed") == std::string::npos) {
      specific = clean;
    }
  }
  if (!any) {
    return {};
  }
  std::string message =
      "No network, or a repository could not be reached. Check the connection and try again.";
  if (!specific.empty()) {
    message += " " + specific;
  }
  return message;
}

std::string hide_base_codename(const std::string& text) {
  static const std::string kCodename = "excalibur";
  std::string out;
  out.reserve(text.size());
  size_t i = 0;
  while (i < text.size()) {
    bool match = i + kCodename.size() <= text.size();
    for (size_t k = 0; match && k < kCodename.size(); ++k) {
      match = std::tolower(static_cast<unsigned char>(text[i + k])) == kCodename[k];
    }
    if (!match) {
      out.push_back(text[i++]);
      continue;
    }
    const size_t after = i + kCodename.size();
    const bool suffixed = after < text.size() && text[after] == '-' &&
                          after + 1 < text.size() &&
                          std::isalnum(static_cast<unsigned char>(text[after + 1]));
    if (suffixed) {
      // Drop "excalibur-" and keep the suite suffix (backports, security, ...).
      i = after + 1;
    } else {
      out += "release";
      i = after;
    }
  }
  return out;
}

bool host_is_or_subdomain(const std::string& host, const std::string& parent) {
  if (host.empty() || parent.empty()) {
    return false;
  }
  if (host == parent) {
    return true;
  }
  if (host.size() <= parent.size() + 1) {
    return false;
  }
  const size_t at = host.size() - parent.size();
  return host[at - 1] == '.' && host.compare(at, parent.size(), parent) == 0;
}

std::vector<std::string> vendor_key_download_hosts(const std::string& key_url) {
  std::vector<std::string> hosts;
  const std::string host = host_of(key_url);
  if (host.empty()) {
    return hosts;
  }
  hosts.push_back(host);
  std::string lower = host;
  for (char& c : lower) {
    c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
  }
  // packagecloud.io (Slack) redirects signing keys to CloudFront.
  if (lower == "packagecloud.io" || host_is_or_subdomain(lower, "packagecloud.io")) {
    hosts.push_back("cloudfront.net");
  }
  return hosts;
}

bool url_host_allowed(const std::string& url, const std::vector<std::string>& parents) {
  if (!valid_https_url(url)) {
    return false;
  }
  const std::string rest = url.substr(8);
  const auto slash = rest.find('/');
  std::string hostport = rest.substr(0, slash);
  const auto colon = hostport.find(':');
  if (colon != std::string::npos) {
    const std::string port = hostport.substr(colon + 1);
    if (port != "443" || port.empty()) {
      return false;
    }
    hostport = hostport.substr(0, colon);
  }
  if (hostport.empty() || hostport.find(':') != std::string::npos) {
    return false;
  }
  std::string host = hostport;
  for (char& c : host) {
    c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
  }
  for (const auto& parent : parents) {
    std::string want = parent;
    for (char& c : want) {
      c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
    }
    if (host_is_or_subdomain(host, want)) {
      return true;
    }
  }
  return false;
}

bool valve_fingerprint_trusted(const std::string& fingerprint) {
  std::string hex;
  for (unsigned char c : fingerprint) {
    if (c == ' ') {
      continue;
    }
    hex.push_back(static_cast<char>(std::toupper(c)));
  }
  // Published Valve apt signing keys. InRelease is signed by one of these.
  // https://repo.steampowered.com/steam/archive/stable/steam.gpg
  return hex == "BA1816EF8E75005FCF5E27A1F24AEA9FB05498B7" ||
         hex == "DB23C56BF0F377FD02970A2A84706F31879D59CB";
}

std::vector<std::string> gpg_validsig_fingerprints(const std::string& status) {
  std::vector<std::string> out;
  std::istringstream in(status);
  std::string line;
  while (std::getline(in, line)) {
    if (!line.empty() && line.back() == '\r') {
      line.pop_back();
    }
    const std::string tag = "[GNUPG:] VALIDSIG ";
    if (line.rfind(tag, 0) != 0) {
      continue;
    }
    std::string rest = line.substr(tag.size());
    const auto sp = rest.find(' ');
    if (sp != std::string::npos) {
      rest = rest.substr(0, sp);
    }
    if (rest.size() >= 40) {
      out.push_back(rest);
    }
  }
  return out;
}

bool inrelease_sha256(const std::string& inrelease, const std::string& relative_path, std::string* hex,
                      long long* size) {
  bool in_sha = false;
  std::istringstream in(inrelease);
  std::string line;
  while (std::getline(in, line)) {
    if (!line.empty() && line.back() == '\r') {
      line.pop_back();
    }
    if (!in_sha) {
      if (line == "SHA256:") {
        in_sha = true;
      }
      continue;
    }
    if (line.empty()) {
      break;
    }
    if (line[0] != ' ') {
      break;
    }
    std::istringstream row(trim_copy(line));
    std::string hash;
    std::string bytes;
    std::string path;
    if (!(row >> hash >> bytes >> path)) {
      continue;
    }
    if (path != relative_path || hash.size() != 64) {
      continue;
    }
    char* end = nullptr;
    const long long n = std::strtoll(bytes.c_str(), &end, 10);
    if (end == bytes.c_str() || n < 0) {
      continue;
    }
    if (hex != nullptr) {
      *hex = hash;
    }
    if (size != nullptr) {
      *size = n;
    }
    return true;
  }
  return false;
}

bool packages_record(const std::string& packages_text, const std::string& package, std::string* sha256,
                     long long* size, std::string* filename, std::string* maintainer,
                     std::string* architecture) {
  std::istringstream in(packages_text);
  std::string line;
  std::string cur_pkg;
  std::string cur_arch;
  std::string cur_sha;
  std::string cur_file;
  std::string cur_maint;
  long long cur_size = -1;
  bool in_stanza = false;
  auto finish = [&]() {
    if (!in_stanza) {
      return false;
    }
    in_stanza = false;
    if (cur_pkg == package && (cur_arch == "amd64" || cur_arch == "all") && cur_sha.size() == 64 &&
        cur_size >= 0 && !cur_file.empty()) {
      if (sha256 != nullptr) {
        *sha256 = cur_sha;
      }
      if (size != nullptr) {
        *size = cur_size;
      }
      if (filename != nullptr) {
        *filename = cur_file;
      }
      if (maintainer != nullptr) {
        *maintainer = cur_maint;
      }
      if (architecture != nullptr) {
        *architecture = cur_arch;
      }
      return true;
    }
    cur_pkg.clear();
    cur_arch.clear();
    cur_sha.clear();
    cur_file.clear();
    cur_maint.clear();
    cur_size = -1;
    return false;
  };
  while (std::getline(in, line)) {
    if (!line.empty() && line.back() == '\r') {
      line.pop_back();
    }
    if (line.empty()) {
      if (finish()) {
        return true;
      }
      continue;
    }
    const auto colon = line.find(':');
    if (colon == std::string::npos) {
      continue;
    }
    const std::string key = line.substr(0, colon);
    const std::string value = trim_copy(line.substr(colon + 1));
    if (key == "Package") {
      if (in_stanza && finish()) {
        return true;
      }
      cur_pkg = value;
      in_stanza = true;
    } else if (key == "Architecture") {
      cur_arch = value;
    } else if (key == "SHA256") {
      cur_sha = value;
    } else if (key == "Size") {
      char* end = nullptr;
      cur_size = std::strtoll(value.c_str(), &end, 10);
      if (end == value.c_str()) {
        cur_size = -1;
      }
    } else if (key == "Filename") {
      cur_file = value;
    } else if (key == "Maintainer") {
      cur_maint = value;
    }
  }
  return finish();
}

bool deb_control_ok(const std::string& package, const std::string& maintainer,
                    const std::string& architecture, const std::vector<std::string>& expected_packages,
                    const std::string& maintainer_substring, std::string* error) {
  if (!valid_package_name(package)) {
    if (error != nullptr) {
      *error = "The downloaded package has an unexpected name.";
    }
    return false;
  }
  bool name_ok = false;
  for (const auto& expected : expected_packages) {
    if (expected == package) {
      name_ok = true;
    }
  }
  if (!name_ok) {
    if (error != nullptr) {
      *error = "The downloaded package is " + package + ", which is not the package in the catalog.";
    }
    return false;
  }
  if (maintainer_substring.empty() || maintainer.find(maintainer_substring) == std::string::npos) {
    if (error != nullptr) {
      *error = "The downloaded package is not from the expected publisher.";
    }
    return false;
  }
  if (architecture != "amd64" && architecture != "all") {
    if (error != nullptr) {
      *error = "The downloaded package is for " + architecture + ", not this computer.";
    }
    return false;
  }
  return true;
}

std::string apt_pin_text(const std::string& origin, const std::string& codename,
                         const std::vector<std::string>& packages) {
  if (!safe_pin_token(origin, true) || !safe_pin_token(codename, false) || packages.empty()) {
    return {};
  }
  for (const auto& pkg : packages) {
    if (!valid_package_name(pkg)) {
      return {};
    }
  }
  std::string names = join(packages, " ");
  std::string out;
  out += "Explanation: Limit this repository to its own packages so it cannot replace Devuan packages.\n";
  out += "Package: *\n";
  out += "Pin: release o=" + origin + ", n=" + codename + "\n";
  out += "Pin-Priority: -1\n";
  out += "\n";
  out += "Explanation: Allow the packages this repository is meant to provide.\n";
  out += "Package: " + names + "\n";
  out += "Pin: release o=" + origin + ", n=" + codename + "\n";
  out += "Pin-Priority: 500\n";
  return out;
}

std::string preferences_path_for(const std::string& repo_id) {
  if (!valid_app_id(repo_id)) {
    return {};
  }
  return "/etc/apt/preferences.d/lcos-sc-" + repo_id + ".pref";
}

bool valid_preferences_path(const std::string& path) {
  const std::string prefix = "/etc/apt/preferences.d/lcos-sc-";
  const std::string suffix = ".pref";
  if (path.rfind(prefix, 0) != 0 || path.size() <= prefix.size() + suffix.size()) {
    return false;
  }
  if (path.compare(path.size() - suffix.size(), suffix.size(), suffix) != 0) {
    return false;
  }
  const std::string id = path.substr(prefix.size(), path.size() - prefix.size() - suffix.size());
  return valid_app_id(id) && path == preferences_path_for(id);
}

bool looks_like_key_bytes(const std::string& bytes) {
  if (bytes.size() < 16) {
    return false;
  }
  size_t i = 0;
  while (i < bytes.size() &&
         (bytes[i] == ' ' || bytes[i] == '\t' || bytes[i] == '\r' || bytes[i] == '\n')) {
    ++i;
  }
  if (i < bytes.size() && bytes[i] == '<') {
    return false;
  }
  const std::string head = bytes.substr(0, std::min(bytes.size(), size_t{512}));
  if (head.find("BEGIN PGP") != std::string::npos) {
    return true;
  }
  bool binary = false;
  for (unsigned char c : head) {
    if (c == 0 || c < 9 || c >= 0x80) {
      binary = true;
      break;
    }
  }
  if (!binary) {
    return false;
  }
  // OpenPGP packets set the high bit of the first octet.
  return (static_cast<unsigned char>(bytes[0]) & 0x80) != 0;
}

bool looks_like_key_file(const std::string& path) {
  const int fd = ::open(path.c_str(), O_RDONLY | O_NOFOLLOW);
  if (fd < 0) {
    return false;
  }
  char buf[512];
  const ssize_t n = ::read(fd, buf, sizeof buf);
  ::close(fd);
  if (n < 16) {
    return false;
  }
  return looks_like_key_bytes(std::string(buf, buf + n));
}

bool valid_apt_list_path(const std::string& path) {
  const std::string prefix = "/etc/apt/sources.list.d/";
  const std::string suffix = ".list";
  if (path.rfind(prefix, 0) != 0) {
    return false;
  }
  const std::string name = path.substr(prefix.size());
  if (name.size() <= suffix.size() || name.size() > 160 || name.find('/') != std::string::npos ||
      name.find("..") != std::string::npos) {
    return false;
  }
  if (name.compare(name.size() - suffix.size(), suffix.size(), suffix) != 0) {
    return false;
  }
  const std::string base = name.substr(0, name.size() - suffix.size());
  if (base.empty() || base[0] == '.') {
    return false;
  }
  for (unsigned char c : base) {
    if (!(std::isalnum(c) || c == '.' || c == '_' || c == '-' || c == '+')) {
      return false;
    }
  }
  return true;
}

std::string truncate_utf8(const std::string& text, size_t max_bytes, const std::string& suffix) {
  if (text.size() <= max_bytes) {
    return text;
  }
  size_t cut = max_bytes;
  while (cut > 0 && (static_cast<unsigned char>(text[cut]) & 0xC0u) == 0x80u) {
    --cut;
  }
  return text.substr(0, cut) + suffix;
}

bool VendorFileRollback::note_before_write(const std::string& path) {
  if (!armed_ || path.empty()) {
    return false;
  }
  struct stat st;
  return ::lstat(path.c_str(), &st) != 0 && errno == ENOENT;
}

void VendorFileRollback::commit_created(const std::string& path, bool was_absent) {
  if (!armed_ || !was_absent || path.empty()) {
    return;
  }
  for (const auto& existing : created_) {
    if (existing == path) {
      return;
    }
  }
  created_.push_back(path);
}

void VendorFileRollback::disarm() {
  armed_ = false;
  created_.clear();
}

std::vector<std::string> VendorFileRollback::rollback() {
  std::vector<std::string> removed;
  if (!armed_) {
    return removed;
  }
  armed_ = false;
  for (auto it = created_.rbegin(); it != created_.rend(); ++it) {
    struct stat st;
    if (::lstat(it->c_str(), &st) != 0) {
      continue;
    }
    if (S_ISLNK(st.st_mode) || !S_ISREG(st.st_mode)) {
      continue;
    }
    if (::unlink(it->c_str()) == 0) {
      removed.push_back(*it);
    }
  }
  created_.clear();
  return removed;
}

}  // namespace sc
}  // namespace lcos
