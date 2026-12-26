// SPDX-License-Identifier: GPL-3.0-or-later

#include "aptinfo.hpp"
#include "aptrate.hpp"
#include "process.hpp"
#include "safety.hpp"

#include <clocale>
#include <climits>
#include <cstdio>
#include <fcntl.h>
#include <glib.h>
#include <string>
#include <unistd.h>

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
  check(valid_https_url("https://d3fo0g5hm7lbuv.cloudfront.net/slack.gpg?Expires=1&Signature=abc"),
        "https query strings may contain &");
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
  check(deb822.find("Components: main\n") != std::string::npos, "deb822 keeps components");
  repo.suites = "noble\nURIs: http://evil";
  check(deb822_sources(repo).empty(), "newline in a suite is rejected");

  Repo flat;
  flat.uris = "https://download.sublimetext.com/";
  flat.suites = "apt/stable/";
  flat.architectures = "amd64";
  flat.signed_by = "/usr/share/keyrings/sublime-text-archive-keyring.asc";
  check(repo_is_flat(flat), "sublime suite is a flat repository");
  const std::string flat_deb822 = deb822_sources(flat);
  check(flat_deb822.find("Suites: apt/stable/\n") != std::string::npos, "flat deb822 suite");
  check(flat_deb822.find("Components:") == std::string::npos, "flat deb822 omits Components");
  check(flat_deb822.find("Signed-By: /usr/share/keyrings/sublime-text-archive-keyring.asc") !=
            std::string::npos,
        "flat deb822 signed-by");
  Repo missing_component = repo;
  missing_component.suites = "stable";
  missing_component.components.clear();
  missing_component.architectures = "amd64";
  missing_component.signed_by = "/usr/share/keyrings/ladybird-archive-keyring.asc";
  missing_component.uris = "https://apt.ladybird.org/";
  check(!repo_is_flat(missing_component), "empty components without a trailing slash is not flat");
  check(deb822_sources(missing_component).empty(), "empty components rejected unless the repo is flat");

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
  double fraction = -1;
  check(parse_c_double("0.500", &fraction) && fraction > 0.49 && fraction < 0.51, "c double");
  check(!parse_c_double("0,500", &fraction), "comma is not a decimal point");
  const char* saved = std::setlocale(LC_NUMERIC, nullptr);
  const std::string saved_locale = saved != nullptr ? saved : "C";
  if (std::setlocale(LC_NUMERIC, "de_DE.UTF-8") != nullptr ||
      std::setlocale(LC_NUMERIC, "fr_FR.UTF-8") != nullptr) {
    const HelperLine comma = parse_helper_line("PROGRESS 0.500");
    check(comma.kind == HelperLineKind::Progress && comma.progress > 0.49 && comma.progress < 0.51,
          "progress ignores the numeric locale");
    std::setlocale(LC_NUMERIC, saved_locale.c_str());
  } else {
    const HelperLine comma = parse_helper_line("PROGRESS 0.500");
    check(comma.progress > 0.49 && comma.progress < 0.51, "progress fraction");
  }
  check(parse_helper_line("LOG Reading package lists...").kind == HelperLineKind::Log, "log line");
  check(parse_helper_line("ERROR Could not get lock").kind == HelperLineKind::Error, "error line");
  check(parse_helper_line("OK").kind == HelperLineKind::Ok, "ok line");

  check(catalog_path_is_system("/usr/share/lcos-software-center/catalog.ini"), "system catalog path");
  check(catalog_path_is_system("/usr/local/share/lcos-software-center/catalog.ini"),
        "usr-local catalog path");
  check(!catalog_path_is_system("/agent/repos/LCOSSoftwareCenter/data/catalog.ini"),
        "build tree catalog is not a system path");
  check(!catalog_path_is_system("/tmp/catalog.ini"), "tmp catalog rejected");
  check(!catalog_path_is_system("/usr/share/lcos-software-center/../../tmp/catalog.ini"),
        "catalog path traversal rejected");
  std::string trust_error;
  check(catalog_metadata_trusted("/usr/share/lcos-software-center/catalog.ini", false, true, 0, 0644,
                                 &trust_error),
        "root-owned catalog is trusted");
  check(!catalog_metadata_trusted("/usr/share/lcos-software-center/catalog.ini", false, true, 1000, 0644,
                                  &trust_error),
        "user-owned catalog is refused");
  check(!catalog_metadata_trusted("/usr/share/lcos-software-center/catalog.ini", false, true, 0, 0666,
                                  &trust_error),
        "world-writable catalog is refused");
  check(!catalog_metadata_trusted("/usr/share/lcos-software-center/catalog.ini", false, true, 0, 0664,
                                  &trust_error),
        "group-writable catalog is refused");
  check(!catalog_metadata_trusted("/usr/share/lcos-software-center/catalog.ini", true, true, 0, 0644,
                                  &trust_error),
        "symlink catalog is refused");
  check(!catalog_metadata_trusted("/agent/repos/LCOSSoftwareCenter/data/catalog.ini", false, true, 0, 0644,
                                  &trust_error),
        "root-owned build tree catalog is still refused");
  check(directory_metadata_trusted(false, true, 0, 0755), "root directory trusted");
  check(!directory_metadata_trusted(false, true, 0, 0777), "world-writable directory refused");

  const char* kSizeSim =
      "The following additional packages will be installed:\n"
      "  libreoffice-core libreoffice-writer\n"
      "The following NEW packages will be installed:\n"
      "  libreoffice libreoffice-core libreoffice-writer\n"
      "0 upgraded, 3 newly installed, 0 to remove and 0 not upgraded.\n"
      "Need to get 250 MB of archives.\n"
      "After this operation, 900 MB of additional disk space will be used.\n";
  const AptSizeSummary sizes = parse_apt_size_summary(kSizeSim);
  check(sizes.have_download && sizes.download_bytes == 250LL * 1000 * 1000, "download total is 250 MB");
  check(sizes.have_disk && !sizes.disk_freed && sizes.disk_bytes == 900LL * 1000 * 1000,
        "installed total is 900 MB");
  const AptSizeSummary partial = parse_apt_size_summary(
      "Need to get 518 kB/250 MB of archives.\n"
      "After this operation, 12.4 MB disk space will be freed.\n");
  check(partial.have_download && partial.download_bytes == 250LL * 1000 * 1000,
        "slash form uses the full archive size");
  check(partial.disk_freed && partial.disk_bytes > 12LL * 1000 * 1000, "freed size parsed");
  const auto fresh = parse_apt_package_list(kSizeSim, "The following NEW packages will be installed:");
  check(fresh.size() == 3, "new package list includes dependencies");

  const std::string net = repository_fetch_error(
      "Err:1 http://deb.devuan.org/merged excalibur InRelease\n"
      "  Temporary failure resolving 'deb.devuan.org'\n"
      "W: Failed to fetch http://deb.devuan.org/merged/dists/excalibur/InRelease  Temporary failure "
      "resolving 'deb.devuan.org'\n"
      "W: Some index files failed to download. They have been ignored, or old ones used instead.\n");
  check(net.find("No network") != std::string::npos && net.find("Temporary failure resolving") != std::string::npos,
        "fetch failure becomes a network message");
  check(repository_fetch_error("Reading package lists...\n").empty(), "clean update is not a network error");

  // The base codename must not reach the user in error details or the log.
  const std::string backports_fail =
      "W: Failed to fetch http://deb.devuan.org/merged/dists/excalibur-backports/InRelease  "
      "Connection failed [IP: 198.18.128.9 80]";
  const std::string net2 = repository_fetch_error(
      "Err:4 http://deb.devuan.org/merged excalibur-backports InRelease\n"
      "  Connection failed [IP: 198.18.128.9 80]\n" + backports_fail + "\n"
      "W: Some index files failed to download. They have been ignored, or old ones used instead.\n");
  const std::string shown2 = hide_base_codename(net2);
  check(shown2.find("No network") != std::string::npos, "backports fetch failure is a network message");
  check(shown2.find("http://deb.devuan.org/merged/dists/backports/InRelease") != std::string::npos,
        "network details keep the URL with the codename removed");
  check(shown2.find("Connection failed [IP: 198.18.128.9 80]") != std::string::npos,
        "network details keep the failure reason");
  check(shown2.find("xcalibur") == std::string::npos && shown2.find("XCALIBUR") == std::string::npos,
        "network details do not show the base codename");
  check(hide_base_codename(net).find("dists/release/InRelease") != std::string::npos,
        "bare codename in a dists URL becomes release");
  check(hide_base_codename("Err:1 http://deb.devuan.org/merged excalibur InRelease") ==
            "Err:1 http://deb.devuan.org/merged release InRelease",
        "bare codename as a suite name becomes release");
  check(hide_base_codename("excalibur-security excalibur-updates") == "security updates",
        "security and updates suites lose the codename prefix");
  check(hide_base_codename("EXCALIBUR-BACKPORTS Excalibur") == "BACKPORTS release",
        "codename matching ignores case");
  check(hide_base_codename("Get:1 https://lcos.lunduke.com/apt lcos-beta InRelease [12.3 kB]") ==
            "Get:1 https://lcos.lunduke.com/apt lcos-beta InRelease [12.3 kB]",
        "lines without the codename are unchanged");
  check(hide_base_codename("excalibur-").find("xcalibur") == std::string::npos &&
            hide_base_codename("") == "",
        "trailing dash and empty text are handled");

  check(valve_fingerprint_trusted("BA1816EF8E75005FCF5E27A1F24AEA9FB05498B7"), "2012 valve key");
  check(valve_fingerprint_trusted("DB23C56BF0F377FD02970A2A84706F31879D59CB"), "2025 valve key");
  check(!valve_fingerprint_trusted("AAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAA"), "unknown key refused");
  const auto sigs = gpg_validsig_fingerprints(
      "[GNUPG:] VALIDSIG BA1816EF8E75005FCF5E27A1F24AEA9FB05498B7 2026-07-15 1752571448 0 4 0 1 8 01\n");
  check(sigs.size() == 1 && valve_fingerprint_trusted(sigs[0]), "validsig fingerprint");
  check(url_host_allowed("https://repo.steampowered.com/steam/archive/stable/steam_latest.deb",
                         {"steampowered.com", "steamstatic.com"}),
        "valve host allowed");
  check(!url_host_allowed("https://evil.example/steam.deb", {"steampowered.com"}), "other host refused");
  check(!url_host_allowed("http://repo.steampowered.com/steam.deb", {"steampowered.com"}),
        "http steam url refused");
  check(!url_host_allowed("https://notsteampowered.com/steam.deb", {"steampowered.com"}),
        "lookalike host refused");
  const auto slack_hosts =
      vendor_key_download_hosts("https://packagecloud.io/slacktechnologies/slack/gpgkey");
  check(url_host_allowed("https://packagecloud.io/slacktechnologies/slack/gpgkey", slack_hosts),
        "slack key host allowed");
  check(url_host_allowed(
            "https://d3fo0g5hm7lbuv.cloudfront.net/925/1150/gpg/slack.pub.gpg?Expires=1&Signature=abc",
            slack_hosts),
        "slack packagecloud redirect to cloudfront allowed");
  check(!url_host_allowed("https://evil.example/slack.gpg", slack_hosts),
        "slack key redirect to another site refused");
  const auto chrome_hosts =
      vendor_key_download_hosts("https://dl.google.com/linux/linux_signing_key.pub");
  check(url_host_allowed("https://dl.google.com/linux/linux_signing_key.pub", chrome_hosts),
        "chrome key host allowed");
  check(!url_host_allowed("https://d3fo0g5hm7lbuv.cloudfront.net/chrome.pub", chrome_hosts),
        "chrome key stays on Google's host");
  std::string deb_error;
  check(deb_control_ok("steam-launcher", "Valve Corporation <linux@steampowered.com>", "amd64",
                       {"steam-launcher"}, "Valve", &deb_error),
        "steam control fields");
  check(!deb_control_ok("steam-launcher", "Someone Else", "amd64", {"steam-launcher"}, "Valve", &deb_error),
        "wrong publisher refused");
  check(!deb_control_ok("not-steam", "Valve Corporation", "amd64", {"steam-launcher"}, "Valve", &deb_error),
        "wrong package name refused");
  const std::string pin = apt_pin_text("Ladybird", "noble", {"ladybird"});
  check(pin.find("Package: *\n") != std::string::npos && pin.find("Pin-Priority: -1\n") != std::string::npos &&
            pin.find("Package: ladybird\n") != std::string::npos &&
            pin.find("Pin: release o=Ladybird, n=noble\n") != std::string::npos,
        "ladybird pin text");
  check(apt_pin_text("Ladybird\nURIs: http://evil", "noble", {"ladybird"}).empty(), "bad pin origin rejected");
  check(valid_preferences_path("/etc/apt/preferences.d/lcos-sc-ladybird.pref"), "pin path");
  check(!valid_preferences_path("/etc/apt/preferences.d/ladybird.pref"), "unscoped pin path rejected");
  check(valid_apt_list_path("/etc/apt/sources.list.d/steam-stable.list"), "steam list path");

  const std::string spotify_key(
      "\x99\x02\x0d\x04i \x16\xfb\x01\x10\x00\xa9\x84\xb4\x62\x12"
      "\xed\x48\x2d\x67\x8a\x7f\x9a\xc1\xa2\x77\x46\x25\x6a\xf9\xdb\x10\xd9<\x27",
      34);
  check(looks_like_key_bytes(spotify_key), "spotify binary key with '<' is accepted");
  check(looks_like_key_bytes("-----BEGIN PGP PUBLIC KEY BLOCK-----\n\nmQINBG...\n"),
        "armored key is accepted");
  check(!looks_like_key_bytes("<html><body>Not Found</body></html>"), "html error page rejected");
  check(!looks_like_key_bytes("Not Found\n"), "plain error page rejected");
  check(!looks_like_key_bytes("short"), "short file rejected");

  CaptureOptions cancel_opt;
  cancel_opt.timeout_sec = 5;
  cancel_opt.should_stop = [] { return true; };
  const CommandOutput cancelled = capture_command({"/bin/sleep", "8"}, cancel_opt);
  check(cancelled.spawn_error == "Cancelled.", "capture_command stops when cancel is requested");

  const char* kInRelease =
      "SHA256:\n"
      " ed846bba87d7b831aa648dc6a92c759bba60551d940b1397c7d4cf60c261da57 2657 "
      "steam/binary-amd64/Packages\n"
      "SHA1:\n"
      " aaaa 1 steam/binary-amd64/Packages\n";
  std::string listed;
  long long listed_size = 0;
  check(inrelease_sha256(kInRelease, "steam/binary-amd64/Packages", &listed, &listed_size) &&
            listed_size == 2657 && listed.rfind("ed846bba", 0) == 0,
        "inrelease sha256");
  const char* kPackages =
      "Package: steam-launcher\n"
      "Architecture: amd64\n"
      "Maintainer: Valve Corporation <linux@steampowered.com>\n"
      "Filename: pool/steam/s/steam/steam-launcher_1.0.0.87_amd64.deb\n"
      "Size: 20379390\n"
      "SHA256: 765aba9a0ed339a50226ceb614fcc9879a991ba184098bc8de920efb12c714a4\n"
      "\n";
  std::string sha;
  long long sz = 0;
  std::string file;
  std::string who;
  std::string arch;
  check(packages_record(kPackages, "steam-launcher", &sha, &sz, &file, &who, &arch) && sz == 20379390 &&
            arch == "amd64" && who.find("Valve") != std::string::npos,
        "packages record");

  const TransactionSize cmatrix = simulate_install_size({"cmatrix"});
  const Candidate named = apt_candidate({"cmatrix"});
  if (cmatrix.known && named.download_bytes > 0) {
    check(cmatrix.download_bytes > named.download_bytes,
          "simulated download includes dependencies, not only cmatrix");
    check(cmatrix.disk_bytes > named.installed_kb * 1024L,
          "simulated install size includes dependencies");
  } else if (!cmatrix.known) {
    std::fprintf(stderr, "note: apt-get -s install cmatrix did not produce a size (skipped live size check)\n");
  }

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

  // H1 regression: pipe-EOF cancellation detects closed write end, ignores /dev/null.
  {
    int pfd[2] = {-1, -1};
    check(::pipe2(pfd, O_CLOEXEC) == 0, "pipe2 opens for H1 cancel test");
    if (pfd[0] >= 0 && pfd[1] >= 0) {
      check(!stdin_pipe_closed(pfd[0]), "open cancel pipe does not report closed");
      ::close(pfd[1]);
      pfd[1] = -1;
      check(stdin_pipe_closed(pfd[0]), "closed cancel pipe reports closed (POLLHUP)");
      CaptureOptions pipe_cancel_opt;
      pipe_cancel_opt.timeout_sec = 5;
      pipe_cancel_opt.should_stop = [fd = pfd[0]] { return stdin_pipe_closed(fd); };
      const CommandOutput stopped = capture_command({"/bin/sleep", "8"}, pipe_cancel_opt);
      check(stopped.spawn_error == "Cancelled.",
            "capture_command cancels promptly on closed stdin pipe");
      ::close(pfd[0]);
    }
    const int devnull = ::open("/dev/null", O_RDONLY | O_CLOEXEC);
    check(devnull >= 0, "/dev/null opens for H1 non-cancel check");
    if (devnull >= 0) {
      check(!stdin_pipe_closed(devnull), "/dev/null stdin does not spuriously cancel");
      ::close(devnull);
    }
  }

  // L3 regression: UTF-8 safe truncation never splits multi-byte characters.
  {
    check(truncate_utf8("hello", 10) == "hello", "truncate_utf8 keeps short strings");
    // "abc" (3) + "…" (3 bytes: E2 80 A6) + "def" (3)
    const std::string s3 = "abc\xE2\x80\xA6""def";
    for (size_t cap = 0; cap <= s3.size(); ++cap) {
      const std::string out = truncate_utf8(s3, cap, "...");
      check(g_utf8_validate(out.data(), static_cast<gssize>(out.size()), nullptr) != FALSE,
            "truncate_utf8 3-byte boundary stays valid UTF-8");
    }
    check(truncate_utf8(s3, 4, "...") == "abc...", "truncate_utf8 steps back before 3-byte char");
    check(truncate_utf8(s3, 5, "...") == "abc...", "truncate_utf8 steps back across 3-byte tail");
    check(truncate_utf8(s3, 6, "...") == "abc\xE2\x80\xA6...", "truncate_utf8 keeps full 3-byte char");
    // 4-byte emoji "🚀" (F0 9F 9A 80)
    const std::string s4 = "ab\xF0\x9F\x9A\x80""cd";
    for (size_t cap = 0; cap <= s4.size(); ++cap) {
      const std::string out = truncate_utf8(s4, cap, "...");
      check(g_utf8_validate(out.data(), static_cast<gssize>(out.size()), nullptr) != FALSE,
            "truncate_utf8 4-byte boundary stays valid UTF-8");
    }
    check(truncate_utf8(s4, 5, "...") == "ab...", "truncate_utf8 steps back before 4-byte char");
  }

  // L1 regression: huge ETA strings must clamp without signed integer overflow under UBSan.
  {
    const lcos::sc::AptRate huge =
        lcos::sc::parse_apt_rate("999999999h 999999999min 999999999s");
    check(huge.have_eta, "L1: huge ETA sets have_eta");
    check(huge.eta_sec == INT_MAX, "L1: huge ETA clamps to INT_MAX");

    const lcos::sc::AptRate huge_rate =
        lcos::sc::parse_apt_rate("1024 99999999999999999999");
    check(huge_rate.have_speed && huge_rate.have_eta, "L1: huge RATE line parses");
    check(huge_rate.eta_sec == INT_MAX, "L1: huge RATE ETA clamps to INT_MAX");
  }

  // M2 regression: VendorFileRollback removes newly created vendor files on failure,
  // preserves pre-existing files and symlinks, and leaves files intact after disarm().
  {
    char tmpl[] = "/tmp/lcos-sc-rollback-XXXXXX";
    char* dir = ::mkdtemp(tmpl);
    check(dir != nullptr, "M2: mkdtemp succeeded");
    if (dir != nullptr) {
      const std::string base(dir);
      const std::string preexisting = base + "/existing.sources";
      const std::string created_key = base + "/vendor.gpg";
      const std::string created_src = base + "/vendor.sources";
      const std::string created_pin = base + "/vendor.pref";
      const std::string created_link = base + "/vendor.link";

      auto touch_file = [](const std::string& path, const char* data) {
        FILE* f = std::fopen(path.c_str(), "wb");
        if (f != nullptr) {
          std::fputs(data, f);
          std::fclose(f);
        }
      };
      touch_file(preexisting, "keep-me\n");

      lcos::sc::VendorFileRollback rb;
      const bool pre_absent = rb.note_before_write(preexisting);
      check(!pre_absent, "M2: pre-existing file reported as not absent");
      rb.commit_created(preexisting, pre_absent);

      const bool key_absent = rb.note_before_write(created_key);
      check(key_absent, "M2: missing keyring reported as absent");
      touch_file(created_key, "key");
      rb.commit_created(created_key, key_absent);

      const bool src_absent = rb.note_before_write(created_src);
      touch_file(created_src, "sources");
      rb.commit_created(created_src, src_absent);

      const bool pin_absent = rb.note_before_write(created_pin);
      touch_file(created_pin, "pin");
      rb.commit_created(created_pin, pin_absent);

      const bool link_absent = rb.note_before_write(created_link);
      check(::symlink(preexisting.c_str(), created_link.c_str()) == 0, "M2: symlink created");
      rb.commit_created(created_link, link_absent);

      const std::vector<std::string> removed = rb.rollback();
      check(removed.size() == 3, "M2: rollback removed exactly 3 newly created regular files");
      check(g_file_test(preexisting.c_str(), G_FILE_TEST_EXISTS) != FALSE,
            "M2: pre-existing file preserved");
      check(g_file_test(created_key.c_str(), G_FILE_TEST_EXISTS) == FALSE,
            "M2: newly created keyring removed");
      check(g_file_test(created_src.c_str(), G_FILE_TEST_EXISTS) == FALSE,
            "M2: newly created sources removed");
      check(g_file_test(created_pin.c_str(), G_FILE_TEST_EXISTS) == FALSE,
            "M2: newly created pin removed");
      check(g_file_test(created_link.c_str(), G_FILE_TEST_IS_SYMLINK) != FALSE,
            "M2: symlink not unlinked by rollback");

      // Disarmed rollback leaves newly created files in place.
      lcos::sc::VendorFileRollback rb2;
      const bool keep_absent = rb2.note_before_write(created_src);
      touch_file(created_src, "keep-after-disarm");
      rb2.commit_created(created_src, keep_absent);
      rb2.disarm();
      check(rb2.rollback().empty(), "M2: disarmed rollback removes nothing");
      check(g_file_test(created_src.c_str(), G_FILE_TEST_EXISTS) != FALSE,
            "M2: disarmed rollback preserves file");

      ::unlink(created_link.c_str());
      ::unlink(created_src.c_str());
      ::unlink(preexisting.c_str());
      ::rmdir(dir);
    }
  }

  if (failures == 0) {
    std::printf("safety tests: ok\n");
  }
  return failures == 0 ? 0 : 1;
}
