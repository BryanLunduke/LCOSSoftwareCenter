// SPDX-License-Identifier: GPL-3.0-or-later

#include "process.hpp"
#include "safety.hpp"

#include <cstdio>
#include <string>

namespace {

int failures = 0;

void check(bool ok, const std::string& what) {
  if (!ok) {
    ++failures;
    std::fprintf(stderr, "FAIL: %s\n", what.c_str());
  }
}

const char* kHtopSim =
    "The following packages were automatically installed and are no longer required:\n"
    "  libnl-3-200 libnl-genl-3-200\n"
    "The following packages will be REMOVED:\n"
    "  htop\n"
    "0 upgraded, 0 newly installed, 1 to remove and 0 not upgraded.\n"
    "Remv htop [3.3.0]\n";

const char* kAptSim =
    "The following packages will be REMOVED:\n"
    "  apt apt-transport-https\n"
    "WARNING: The following essential packages will be removed.\n"
    "  apt\n"
    "Remv apt-transport-https [2.8.4]\n"
    "Remv apt [2.8.4]\n";

}  // namespace

int main() {
  using namespace lcos::sc;

  check(valid_app_id("brave-origin"), "app id");
  check(!valid_app_id("Brave") && !valid_app_id("../etc") && !valid_app_id("a/b"), "bad app id");
  check(valid_package_name("libgtk-3-0") && valid_package_name("g++"), "package names");
  check(!valid_package_name("Apt") && !valid_package_name("-bad") && !valid_package_name("a b"),
        "bad package names");
  check(valid_https_url("https://repo.steampowered.com/steam/archive/stable/steam_latest.deb"),
        "steam url");
  check(valid_https_url("https://apt.ladybird.org/ladybird.asc"), "ladybird key url");
  check(!valid_https_url("http://example.com/a.deb"), "http rejected");
  check(!valid_https_url("https://user:pw@example.com/a.deb"), "userinfo rejected");
  check(!valid_https_url("https://example.com/a deb"), "space rejected");
  check(valid_keyring_path("/usr/share/keyrings/ladybird-archive-keyring.asc"), "keyring path");
  check(!valid_keyring_path("/etc/apt/keyrings/ladybird.asc"), "keyring must be /usr/share/keyrings");
  check(!valid_keyring_path("/usr/share/keyrings/../../etc/passwd"), "keyring traversal");
  check(valid_sources_path("/etc/apt/sources.list.d/ladybird.sources"), "sources path");
  check(!valid_sources_path("/etc/apt/sources.list.d/ladybird.list"), "deb822 suffix");
  check(valid_cache_deb_path("/var/cache/lcos-software-center/steam.deb", "steam"), "deb cache");
  check(!valid_cache_deb_path("/tmp/steam.deb", "steam"), "deb outside cache");

  Repo repo;
  repo.uris = "https://apt.ladybird.org/";
  repo.suites = "noble";
  repo.components = "main";
  repo.architectures = "amd64";
  repo.signed_by = "/usr/share/keyrings/ladybird-archive-keyring.asc";
  repo.sources_path = "/etc/apt/sources.list.d/ladybird.sources";
  const std::string deb822 = deb822_sources(repo);
  check(deb822.find("Signed-By: /usr/share/keyrings/ladybird-archive-keyring.asc") !=
            std::string::npos,
        "deb822 signed-by");
  check(deb822.find("Suites: noble") != std::string::npos, "deb822 suite");
  check(deb822.find("Types: deb\n") != std::string::npos, "deb822 type");
  check(deb822.find("apt-key") == std::string::npos && deb822.find("trusted") == std::string::npos,
        "deb822 is not apt-key and not trusted=yes");
  repo.suites = "noble\nURIs: http://evil";
  check(deb822_sources(repo).empty(), "newline in a suite is rejected");

  const auto htop = parse_removed_packages(kHtopSim);
  check(htop.size() == 1 && htop[0] == "htop", "htop simulation ignores autoremove suggestions");
  const auto apt = parse_removed_packages(kAptSim);
  check(apt.size() == 2, "apt simulation lists both packages");

  std::map<std::string, PackageFact> facts;
  PackageFact optional;
  optional.known = true;
  optional.priority = "optional";
  facts["htop"] = optional;
  check(removal_refusal({"htop"}, facts).empty(), "htop may be removed");

  PackageFact required;
  required.known = true;
  required.priority = "required";
  facts["apt"] = required;
  PackageFact extra;
  extra.known = true;
  extra.priority = "optional";
  facts["apt-transport-https"] = extra;
  const std::string why = removal_refusal(apt, facts);
  check(why.find("apt") != std::string::npos && why.find("Nothing was changed") != std::string::npos,
        "required apt is refused");

  PackageFact essential;
  essential.known = true;
  essential.essential = true;
  essential.priority = "required";
  facts["bash"] = essential;
  check(removal_refusal({"bash"}, facts).find("essential") != std::string::npos, "essential refused");

  PackageFact important;
  important.known = true;
  important.priority = "important";
  check(removal_refusal({"hostname"}, {{"hostname", important}}).find("important") !=
            std::string::npos,
        "important priority refused");

  check(removal_refusal({"lcos-base"}, {}).find("protected") != std::string::npos,
        "lcos-base refused even without facts");
  check(removal_refusal({"lcos-desktop"}, {}).find("protected") != std::string::npos,
        "lcos-desktop refused");
  check(removal_refusal({"dpkg"}, {}).find("protected") != std::string::npos, "denylist dpkg");
  check(removal_refusal({"mystery"}, {}).find("could not be checked") != std::string::npos,
        "unknown package fails closed");

  PackageFact prot;
  prot.known = true;
  prot.protected_flag = true;
  prot.priority = "optional";
  check(removal_refusal({"systemd"}, {{"systemd", prot}}).find("protected by dpkg") !=
            std::string::npos,
        "dpkg Protected flag refused");

  const std::string dpkg_text = "bash\tyes\trequired\tno\nhtop\tno\toptional\tno\n";
  const auto parsed = parse_dpkg_facts(dpkg_text);
  check(parsed.at("bash").essential && parsed.at("bash").priority == "required", "bash fact");
  check(!parsed.at("htop").essential && parsed.at("htop").priority == "optional", "htop fact");

  const HelperLine step = parse_helper_line("STEP 2/4 Refresh the package lists");
  check(step.kind == HelperLineKind::Step && step.step == 2 && step.total == 4 &&
            step.text == "Refresh the package lists",
        "step line");
  const HelperLine progress = parse_helper_line("PROGRESS 0.5");
  check(progress.kind == HelperLineKind::Progress && progress.progress > 0.49 &&
            progress.progress < 0.51,
        "progress line");
  check(parse_helper_line("LOG Reading package lists...").kind == HelperLineKind::Log, "log line");
  check(parse_helper_line("ERROR Could not get lock").kind == HelperLineKind::Error, "error line");
  check(parse_helper_line("OK").kind == HelperLineKind::Ok, "ok line");

  const CommandOutput echo = capture_command({"/bin/echo", "hello"});
  check(echo.code == 0 && echo.out == "hello\n", "capture echo");

  const CommandOutput sim = capture_command({"apt-get", "-s", "remove", "apt"});
  if (sim.code < 0 && !sim.spawn_error.empty()) {
    std::fprintf(stderr, "FAIL: apt-get -s did not run: %s\n", sim.spawn_error.c_str());
    ++failures;
  } else {
    const auto removed = parse_removed_packages(sim.out);
    check(!removed.empty(), "simulating removal of apt lists packages");
    std::vector<std::string> query = {
        "dpkg-query", "-W", "-f=${Package}\t${Essential}\t${Priority}\t${Protected}\n"};
    query.insert(query.end(), removed.begin(), removed.end());
    const CommandOutput facts_out = capture_command(query);
    const std::string live = removal_refusal(removed, parse_dpkg_facts(facts_out.out));
    check(!live.empty(), "live apt removal simulation is refused");
  }

  if (failures == 0) {
    std::printf("safety tests: ok\n");
  }
  return failures == 0 ? 0 : 1;
}
