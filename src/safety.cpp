// SPDX-License-Identifier: GPL-3.0-or-later

#include "safety.hpp"

#include <cctype>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <set>
#include <sstream>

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
  if (url.find_first_of(" \t\r\n'\"`$|;&<>\\") != std::string::npos) {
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
  if (!field_ok(repo.suites) || !field_ok(repo.components) || !field_ok(repo.architectures)) {
    return {};
  }
  std::string out;
  out += "Types: deb\n";
  out += "URIs: " + repo.uris + "\n";
  out += "Suites: " + repo.suites + "\n";
  out += "Components: " + repo.components + "\n";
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
    event.progress = std::atof(line.c_str() + 9);
    if (event.progress > 1.0) {
      event.progress /= 100.0;
    }
    if (event.progress < 0.0) {
      event.progress = 0.0;
    }
    if (event.progress > 1.0) {
      event.progress = 1.0;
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

}  // namespace sc
}  // namespace lcos
