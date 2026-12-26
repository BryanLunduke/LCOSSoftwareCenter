// SPDX-License-Identifier: GPL-3.0-or-later
//
// lcos-software-center-priv: the only part that runs as root, through
// pkexec (action org.lunduke.lcos-software-center.manage).
//
//   pkexec /usr/libexec/lcos-software-center-priv install <app-id>
//   pkexec /usr/libexec/lcos-software-center-priv remove  <app-id>
//
// It takes a catalog id, never a package name, URL or path from the
// caller. Package names, key URLs and .deb URLs come from the root-owned
// catalog. Progress is reported on stdout as:
//
//   STEP n/m summary
//   PROGRESS 0.42
//   LOG apt output
//   ERROR one line, then a non-zero exit
//   OK

#include "aptrate.hpp"
#include "aptstamp.hpp"
#include "catalog.hpp"
#include "plan.hpp"
#include "process.hpp"
#include "safety.hpp"

#include <glib.h>

#include <cctype>
#include <cerrno>
#include <clocale>
#include <csignal>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <sstream>
#include <string>
#include <unistd.h>
#include <vector>

#include <fcntl.h>
#include <sys/stat.h>

namespace lcos {
namespace sc {

volatile sig_atomic_t g_cancel = 0;
volatile sig_atomic_t g_dpkg_started = 0;

extern "C" void lcos_sc_on_term(int) {
  if (!g_dpkg_started) {
    g_cancel = 1;
  }
}

void install_helper_signals() {
  ::signal(SIGTERM, lcos_sc_on_term);
  ::signal(SIGINT, lcos_sc_on_term);
  ::signal(SIGPIPE, SIG_IGN);
}

bool stop_requested() {
  if (g_dpkg_started) {
    return false;
  }
  if (g_cancel) {
    return true;
  }
  if (stdin_pipe_closed(STDIN_FILENO)) {
    return true;
  }
  return ::getppid() == 1;
}

void emit_raw(const std::string& line) {
  std::fputs(line.c_str(), stdout);
  std::fputc('\n', stdout);
  std::fflush(stdout);
}

void emit_log(const std::string& line) {
  std::string clean;
  clean.reserve(line.size() + 4);
  clean += "LOG ";
  for (char c : lcos::sc::hide_base_codename(line)) {
    clean.push_back(c == '\n' || c == '\r' ? ' ' : c);
  }
  emit_raw(clean);
}

void emit_error(const std::string& message) {
  std::string clean = "ERROR ";
  const std::string shown = lcos::sc::hide_base_codename(message);
  for (char c : shown) {
    clean.push_back(c == '\n' || c == '\r' ? ' ' : c);
  }
  emit_raw(clean);
  std::fprintf(stderr, "%s\n", shown.c_str());
}

void emit_step(int n, int total, const std::string& summary) {
  emit_raw("STEP " + std::to_string(n) + "/" + std::to_string(total) + " " + summary);
}

void emit_progress(double fraction) {
  if (fraction < 0) {
    fraction = 0;
  }
  if (fraction > 1) {
    fraction = 1;
  }
  char buf[64];
  std::snprintf(buf, sizeof buf, "PROGRESS %.3f", fraction);
  emit_raw(buf);
}

void emit_rate(const AptRate& rate) {
  if (!rate.have_speed && !rate.have_eta) {
    return;
  }
  char buf[96];
  std::snprintf(buf, sizeof buf, "RATE %.0f %d", rate.have_speed ? rate.bytes_per_sec : 0.0,
                rate.have_eta ? rate.eta_sec : -1);
  emit_raw(buf);
}

bool has_arg(const std::vector<std::string>& argv, const std::string& word) {
  for (const auto& arg : argv) {
    if (arg == word) {
      return true;
    }
  }
  return false;
}

bool lock_busy(const std::string& log) {
  return log.find("Could not get lock") != std::string::npos ||
         log.find("Unable to lock directory") != std::string::npos ||
         log.find("Unable to acquire the dpkg frontend lock") != std::string::npos;
}

std::string last_useful_line(const std::string& log) {
  std::string last;
  std::string error_line;
  size_t start = 0;
  while (start <= log.size()) {
    size_t end = log.find('\n', start);
    if (end == std::string::npos) {
      end = log.size();
    }
    std::string line = log.substr(start, end - start);
    if (!line.empty() && line.back() == '\r') {
      line.pop_back();
    }
    if (!line.empty()) {
      last = line;
      if (line.rfind("E:", 0) == 0 || line.rfind("W:", 0) == 0 ||
          line.find("essential") != std::string::npos) {
        error_line = line;
      }
    }
    if (end == log.size()) {
      break;
    }
    start = end + 1;
  }
  return !error_line.empty() ? error_line : last;
}

std::string apt_failure(const CommandOutput& result) {
  if (result.spawn_error == "Cancelled.") {
    return result.spawn_error;
  }
  const std::string net = repository_fetch_error(result.out);
  if (!net.empty()) {
    return net;
  }
  if (!result.spawn_error.empty()) {
    return result.spawn_error;
  }
  if (lock_busy(result.out)) {
    return "Another program is installing software. Wait for it to finish, then try again.";
  }
  const std::string line = last_useful_line(result.out);
  if (!line.empty()) {
    return line;
  }
  return "apt-get failed (exit " + std::to_string(result.code) + ").";
}

std::vector<std::string> with_apt_options(const std::vector<std::string>& argv) {
  std::vector<std::string> out = {
      "apt-get",
      "-o",
      "APT::Status-Fd=3",
      "-o",
      "Dpkg::Use-Pty=0",
      "-o",
      "Dpkg::Options::=--force-confdef",
      "-o",
      "Dpkg::Options::=--force-confold",
      "-o",
      "APT::Get::Assume-Yes=true",
      "-o",
      "Acquire::http::Timeout=30",
      "-o",
      "Acquire::https::Timeout=30",
      "-o",
      "Acquire::Retries=1",
  };
  for (size_t i = 1; i < argv.size(); ++i) {
    out.push_back(argv[i]);
  }
  return out;
}

CommandOutput run_apt(const std::vector<std::string>& argv, bool stream, int step, int total) {
  StreamOptions opt;
  opt.apt_status_fd = true;
  opt.should_stop = [] { return stop_requested(); };
  const bool simulate = has_arg(argv, "-s");
  opt.timeout_sec = simulate ? 180 : 2700;
  StreamHandlers handlers;
  handlers.on_status = [](const std::string& line) {
    if (!g_dpkg_started && line.rfind("pmstatus", 0) == 0) {
      g_dpkg_started = 1;
      emit_raw("PHASE dpkg");
    }
    const AptRate rate = parse_apt_rate(line);
    emit_rate(rate);
  };
  if (stream) {
    emit_log("# " + shell_quote_argv(argv));
    handlers.on_log = [](const std::string& line) {
      emit_log(line);
      emit_rate(parse_apt_rate(line));
    };
    handlers.on_progress = [step, total](double fraction) {
      if (total <= 0) {
        return;
      }
      const double overall = (static_cast<double>(step - 1) + fraction) / static_cast<double>(total);
      emit_progress(overall);
    };
  }
  return stream_command(with_apt_options(argv), opt, handlers);
}

std::map<std::string, PackageFact> facts_for(const std::vector<std::string>& names) {
  if (names.empty()) {
    return {};
  }
  std::vector<std::string> argv = {
      "dpkg-query", "-W", "-f=${Package}\t${Essential}\t${Priority}\t${Protected}\n"};
  argv.insert(argv.end(), names.begin(), names.end());
  const CommandOutput got = capture_command(argv);
  return parse_dpkg_facts(got.out);
}

bool refuse_removals(const std::string& simulation, std::string* error) {
  const std::vector<std::string> removed = parse_removed_packages(simulation);
  if (removed.empty()) {
    return true;
  }
  const std::string why = removal_refusal(removed, facts_for(removed));
  if (!why.empty()) {
    *error = why;
    return false;
  }
  return true;
}

bool simulation_ok(const std::vector<std::string>& apt_argv, std::string* error) {
  const CommandOutput result = run_apt(apt_argv, false, 1, 1);
  if (!result.spawn_error.empty() || result.code != 0) {
    *error = "Could not check what apt would change. Nothing was changed. " + apt_failure(result);
    return false;
  }
  return refuse_removals(result.out, error);
}

bool check_remove(const std::vector<std::string>& packages, std::string* error) {
  std::vector<std::string> argv = {"apt-get", "-s", "remove"};
  argv.insert(argv.end(), packages.begin(), packages.end());
  return simulation_ok(argv, error);
}

bool check_install(const std::vector<std::string>& targets, std::string* error) {
  std::vector<std::string> argv = {"apt-get", "-s", "install", "-y"};
  argv.insert(argv.end(), targets.begin(), targets.end());
  return simulation_ok(argv, error);
}

bool run_live_apt(const std::vector<std::string>& argv, int step, int total, std::string* error) {
  const CommandOutput result = run_apt(argv, true, step, total);
  if (!result.spawn_error.empty() || result.code != 0) {
    *error = apt_failure(result);
    return false;
  }
  return true;
}

bool looks_like_key(const std::string& path) { return looks_like_key_file(path); }

bool read_file_bytes(const std::string& path, std::string* out, std::string* error,
                     const std::string& fail) {
  const int fd = ::open(path.c_str(), O_RDONLY | O_NOFOLLOW);
  if (fd < 0) {
    if (error != nullptr) {
      *error = fail;
    }
    return false;
  }
  std::string text;
  char buf[4096];
  while (true) {
    const ssize_t n = ::read(fd, buf, sizeof buf);
    if (n < 0) {
      if (errno == EINTR) {
        continue;
      }
      ::close(fd);
      if (error != nullptr) {
        *error = fail;
      }
      return false;
    }
    if (n == 0) {
      break;
    }
    text.append(buf, buf + n);
  }
  ::close(fd);
  if (out != nullptr) {
    *out = std::move(text);
  }
  return true;
}

bool write_file_atomic(const std::string& path, const std::string& contents, std::string* error) {
  const std::string tmp = path + ".lcos-sc-tmp";
  ::unlink(tmp.c_str());
  const int fd = ::open(tmp.c_str(), O_WRONLY | O_CREAT | O_EXCL | O_NOFOLLOW, 0644);
  if (fd < 0) {
    *error = "Could not write " + path + ".";
    return false;
  }
  size_t off = 0;
  while (off < contents.size()) {
    const ssize_t n = ::write(fd, contents.data() + off, contents.size() - off);
    if (n < 0) {
      if (errno == EINTR) {
        continue;
      }
      ::close(fd);
      ::unlink(tmp.c_str());
      *error = "Could not write " + path + ".";
      return false;
    }
    off += static_cast<size_t>(n);
  }
  if (::fsync(fd) != 0) {
    ::close(fd);
    ::unlink(tmp.c_str());
    *error = "Could not store " + path + ".";
    return false;
  }
  ::close(fd);
  if (::rename(tmp.c_str(), path.c_str()) != 0) {
    ::unlink(tmp.c_str());
    *error = "Could not install " + path + ".";
    return false;
  }
  ::chmod(path.c_str(), 0644);
  return true;
}

std::string header_location(const std::string& headers) {
  std::string found;
  std::istringstream in(headers);
  std::string line;
  while (std::getline(in, line)) {
    if (!line.empty() && line.back() == '\r') {
      line.pop_back();
    }
    std::string lower = line;
    for (char& c : lower) {
      c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
    }
    const std::string key = "location:";
    if (lower.rfind(key, 0) == 0) {
      found = line.substr(key.size());
      while (!found.empty() && (found.front() == ' ' || found.front() == '\t')) {
        found.erase(found.begin());
      }
    }
  }
  return found;
}

std::string redirect_target(const std::string& current, const std::string& location) {
  if (location.rfind("https://", 0) == 0) {
    return location;
  }
  if (location.empty() || location[0] != '/') {
    return {};
  }
  const auto scheme = current.find("://");
  if (scheme == std::string::npos) {
    return {};
  }
  const auto path = current.find('/', scheme + 3);
  const std::string origin = path == std::string::npos ? current : current.substr(0, path);
  return origin + location;
}

bool download(const std::string& url, const std::string& dest, long max_bytes, int timeout_sec,
              const std::vector<std::string>& hosts, std::string* error) {
  if (!url_host_allowed(url, hosts)) {
    *error = "The catalog URL is not an allowed https address.";
    return false;
  }
  const auto slash = dest.rfind('/');
  if (slash == std::string::npos) {
    *error = "Internal error.";
    return false;
  }
  g_mkdir_with_parents(dest.substr(0, slash).c_str(), 0755);
  std::string current = url;
  for (int hop = 0; hop < 5; ++hop) {
    if (stop_requested()) {
      *error = "Cancelled.";
      return false;
    }
    if (!url_host_allowed(current, hosts)) {
      *error = "The download was redirected away from the expected site.";
      return false;
    }
    const std::string tmp = dest + ".partial";
    const std::string hdr = dest + ".headers";
    ::unlink(tmp.c_str());
    ::unlink(hdr.c_str());
    std::vector<std::string> argv = {
        "curl",
        "--proto",
        "=https",
        "--proto-redir",
        "=https",
        "--tlsv1.2",
        "--silent",
        "--show-error",
        "--retry",
        "2",
        "--retry-delay",
        "1",
        "--max-redirs",
        "0",
        "--max-time",
        std::to_string(timeout_sec),
        "--max-filesize",
        std::to_string(max_bytes),
        "--dump-header",
        hdr,
        "--output",
        tmp,
        "--write-out",
        "%{http_code}",
        current,
    };
    emit_log("Downloading " + current);
    CaptureOptions cap;
    cap.c_locale = true;
    cap.timeout_sec = timeout_sec + 20;
    cap.should_stop = [] { return stop_requested(); };
    const CommandOutput result = capture_command(argv, cap);
    if (result.spawn_error == "Cancelled." || stop_requested()) {
      ::unlink(tmp.c_str());
      ::unlink(hdr.c_str());
      *error = "Cancelled.";
      return false;
    }
    const std::string code = result.out;
    const bool redirect = code == "301" || code == "302" || code == "303" || code == "307" || code == "308";
    if (redirect) {
      std::string headers;
      std::string header_error;
      read_file_bytes(hdr, &headers, &header_error, "The download headers could not be read.");
      ::unlink(tmp.c_str());
      ::unlink(hdr.c_str());
      const std::string next = redirect_target(current, header_location(headers));
      if (!url_host_allowed(next, hosts)) {
        *error = "The download was redirected away from the expected site.";
        return false;
      }
      current = next;
      continue;
    }
    struct stat st;
    const bool body_ok = result.code == 0 && result.spawn_error.empty() && code == "200" &&
                         ::lstat(tmp.c_str(), &st) == 0 && S_ISREG(st.st_mode) && !S_ISLNK(st.st_mode) &&
                         st.st_size > 0 && st.st_size <= max_bytes;
    ::unlink(hdr.c_str());
    if (!body_ok) {
      ::unlink(tmp.c_str());
      *error = "Could not download from " + host_of(current) + ".";
      if (!result.spawn_error.empty()) {
        *error += " " + result.spawn_error;
      } else if (!result.err.empty()) {
        *error += " " + last_useful_line(result.err);
      } else if (!code.empty() && code != "200") {
        *error += " HTTP " + code;
      }
      return false;
    }
    if (::rename(tmp.c_str(), dest.c_str()) != 0) {
      ::unlink(tmp.c_str());
      *error = "Could not store the download.";
      return false;
    }
    ::chmod(dest.c_str(), 0644);
    emit_log("Saved " + dest);
    return true;
  }
  *error = "The download was redirected too many times.";
  return false;
}

std::string file_sha256(const std::string& path, std::string* error) {
  const CommandOutput got = capture_command({"/usr/bin/sha256sum", "--", path});
  if (got.code != 0 || got.out.size() < 64) {
    *error = "Could not hash the download.";
    return {};
  }
  const std::string hex = got.out.substr(0, 64);
  for (unsigned char c : hex) {
    if (!std::isxdigit(c)) {
      *error = "Could not hash the download.";
      return {};
    }
  }
  return hex;
}

bool sha_equal(std::string a, std::string b) {
  if (a.size() != b.size()) {
    return false;
  }
  for (size_t i = 0; i < a.size(); ++i) {
    const auto ca = static_cast<unsigned char>(a[i]);
    const auto cb = static_cast<unsigned char>(b[i]);
    if (std::tolower(ca) != std::tolower(cb)) {
      return false;
    }
  }
  return true;
}

// Valve publishes no separate checksum file for steam_latest.deb. The signed
// apt InRelease (verified with the two long-lived Valve keys) names the SHA256
// of the Packages file, and that file names the SHA256 of steam-launcher.
// TLS is required as well, and redirects may only stay on Valve's hosts.
bool verify_steam_deb(const std::string& deb_path, const App& app, std::string* error) {
  const std::vector<std::string> hosts = {"steampowered.com", "steamstatic.com"};
  const std::string key_url = "https://repo.steampowered.com/steam/archive/stable/steam.gpg";
  const std::string release_url = "https://repo.steampowered.com/steam/dists/stable/InRelease";
  const std::string packages_url =
      "https://repo.steampowered.com/steam/dists/stable/steam/binary-amd64/Packages";
  const std::string key_path = std::string(kCacheDir) + "/steam.gpg";
  const std::string release_path = std::string(kCacheDir) + "/steam-InRelease";
  const std::string packages_path = std::string(kCacheDir) + "/steam-Packages";
  if (!download(key_url, key_path, 1024L * 1024L, 60, hosts, error)) {
    return false;
  }
  if (!download(release_url, release_path, 2L * 1024L * 1024L, 60, hosts, error)) {
    return false;
  }
  const CommandOutput gpg = capture_command({"gpgv", "--status-fd", "1", "--keyring", key_path, release_path});
  const std::vector<std::string> sigs = gpg_validsig_fingerprints(gpg.out);
  if (gpg.code != 0 || sigs.empty()) {
    *error = "Valve's package index signature could not be checked.";
    return false;
  }
  for (const auto& sig : sigs) {
    if (!valve_fingerprint_trusted(sig)) {
      *error = "Valve's package index was signed by an unexpected key.";
      return false;
    }
  }
  std::string release;
  if (!read_file_bytes(release_path, &release, error, "Valve's package index could not be read.") ||
      release.empty()) {
    if (error != nullptr && error->empty()) {
      *error = "Valve's package index could not be read.";
    }
    return false;
  }
  std::string listed_sha;
  long long listed_size = 0;
  if (!inrelease_sha256(release, "steam/binary-amd64/Packages", &listed_sha, &listed_size)) {
    *error = "Valve's package index does not name the amd64 package list.";
    return false;
  }
  if (!download(packages_url, packages_path, 2L * 1024L * 1024L, 60, hosts, error)) {
    return false;
  }
  std::string packages_hash_error;
  const std::string got_sha = file_sha256(packages_path, &packages_hash_error);
  if (got_sha.empty() || !sha_equal(got_sha, listed_sha)) {
    *error = packages_hash_error.empty() ? "Valve's package list does not match the signed index."
                                        : packages_hash_error;
    return false;
  }
  std::string packages;
  {
    const int fd = ::open(packages_path.c_str(), O_RDONLY | O_NOFOLLOW);
    if (fd < 0) {
      *error = "Valve's package list could not be read.";
      return false;
    }
    std::string text;
    char buf[4096];
    while (true) {
      const ssize_t n = ::read(fd, buf, sizeof buf);
      if (n < 0) {
        if (errno == EINTR) {
          continue;
        }
        ::close(fd);
        *error = "Valve's package list could not be read.";
        return false;
      }
      if (n == 0) {
        break;
      }
      text.append(buf, buf + n);
    }
    ::close(fd);
    packages = std::move(text);
  }
  std::string sha;
  long long size = 0;
  std::string filename;
  std::string maintainer;
  std::string arch;
  if (!packages_record(packages, "steam-launcher", &sha, &size, &filename, &maintainer, &arch)) {
    *error = "Valve's package list has no steam-launcher entry.";
    return false;
  }
  std::string deb_error;
  const std::string deb_sha = file_sha256(deb_path, &deb_error);
  struct stat st;
  if (deb_sha.empty() || !sha_equal(deb_sha, sha) || ::lstat(deb_path.c_str(), &st) != 0 ||
      st.st_size != size) {
    *error = deb_error.empty() ? "The downloaded Steam package does not match Valve's signed checksum."
                              : deb_error;
    return false;
  }
  auto one_field = [&](const char* name) {
    const CommandOutput got = capture_command({"dpkg-deb", "-f", deb_path, name});
    std::string value = got.out;
    while (!value.empty() && (value.back() == '\n' || value.back() == '\r' || value.back() == ' ')) {
      value.pop_back();
    }
    return got.code == 0 ? value : std::string();
  };
  const std::string pkg = one_field("Package");
  const std::string who = one_field("Maintainer");
  const std::string deb_arch = one_field("Architecture");
  if (who != maintainer || deb_arch != arch) {
    *error = "The downloaded package does not match Valve's package index.";
    return false;
  }
  if (!deb_control_ok(pkg, who, deb_arch, app.packages, "Valve", error)) {
    return false;
  }
  emit_log("Steam package matches Valve's signed index (" + filename + ").");
  return true;
}

bool deb_name_matches(const std::string& path, const App& app, std::string* error) {
  const CommandOutput result = capture_command({"dpkg-deb", "-f", path, "Package"});
  if (result.code != 0) {
    *error = "The downloaded file is not a Debian package.";
    return false;
  }
  std::string name = result.out;
  while (!name.empty() && (name.back() == '\n' || name.back() == '\r' || name.back() == ' ')) {
    name.pop_back();
  }
  if (!valid_package_name(name)) {
    *error = "The downloaded package has an unexpected name.";
    return false;
  }
  for (const auto& pkg : app.packages) {
    if (pkg == name) {
      return true;
    }
  }
  *error = "The downloaded package is " + name + ", which is not the package in the catalog.";
  return false;
}

bool parents_trusted(const std::string& file, std::string* error) {
  std::string dir = file;
  while (true) {
    const auto slash = dir.rfind('/');
    if (slash == std::string::npos || slash == 0) {
      break;
    }
    dir = dir.substr(0, slash);
    struct stat st;
    if (::lstat(dir.c_str(), &st) != 0) {
      *error = "The software catalog directory could not be checked.";
      return false;
    }
    if (!directory_metadata_trusted(S_ISLNK(st.st_mode), S_ISDIR(st.st_mode), st.st_uid, st.st_mode)) {
      *error =
          "The software catalog must sit in directories owned by root and not writable by other users.";
      return false;
    }
    if (dir == "/usr" || dir == "/usr/local") {
      return true;
    }
  }
  *error = "The software catalog must sit under /usr.";
  return false;
}

std::string find_catalog(std::string* error) {
  // The root helper never reads a build-tree catalog. That file is owned by
  // the user who compiled it, so trusting it would let that user choose the
  // packages and URLs the helper fetches.
  const std::string installed = std::string(LCOS_SC_DATADIR) + "/catalog.ini";
  if (!catalog_path_is_system(installed)) {
    *error = "The software catalog is not in a system directory.";
    return {};
  }
  struct stat st;
  if (::lstat(installed.c_str(), &st) != 0) {
    *error = "The software catalog is missing.";
    return {};
  }
  if (!catalog_metadata_trusted(installed, S_ISLNK(st.st_mode), S_ISREG(st.st_mode), st.st_uid, st.st_mode,
                                error)) {
    return {};
  }
  if (!parents_trusted(installed, error)) {
    return {};
  }
  return installed;
}

bool packages_ok(const App& app, std::string* error) {
  if (app.packages.empty()) {
    *error = "The catalog entry has no packages.";
    return false;
  }
  for (const auto& pkg : app.packages) {
    if (!valid_package_name(pkg)) {
      *error = "The catalog package name is not valid.";
      return false;
    }
    if (protected_packages().count(pkg) != 0) {
      *error = pkg + " is protected and cannot be changed here.";
      return false;
    }
  }
  return true;
}

bool execute_fetch(const std::vector<std::string>& argv, const App& app, const Catalog& catalog,
                   std::string* error) {
  if (argv.size() != 3) {
    *error = "Internal error.";
    return false;
  }
  const std::string& url = argv[1];
  const std::string& dest = argv[2];
  if (app.source == SourceType::VendorDeb && url == app.deb_url &&
      valid_cache_deb_path(dest, app.id)) {
    const std::vector<std::string> hosts = {"steampowered.com", "steamstatic.com"};
    if (!url_host_allowed(url, hosts)) {
      *error = "The package URL is not on a Valve site.";
      return false;
    }
    if (!download(url, dest, 512L * 1024L * 1024L, 1800, hosts, error)) {
      return false;
    }
    if (!verify_steam_deb(dest, app, error) || !deb_name_matches(dest, app, error)) {
      ::unlink(dest.c_str());
      return false;
    }
    return true;
  }
  if (app.source == SourceType::VendorRepo) {
    const Repo* repo = catalog.repo(app.repo_id);
    if (repo != nullptr && url == repo->key_url && dest == repo->signed_by &&
        valid_keyring_path(dest)) {
      const std::vector<std::string> hosts = vendor_key_download_hosts(url);
      if (!download(url, dest, 2L * 1024L * 1024L, 120, hosts, error)) {
        return false;
      }
      if (!looks_like_key(dest)) {
        ::unlink(dest.c_str());
        *error = "The file from " + host_of(url) + " is not a PGP key.";
        return false;
      }
      return true;
    }
  }
  *error = "The catalog download does not match this program.";
  return false;
}

bool execute_sources(const std::vector<std::string>& argv, const Catalog& catalog,
                     std::string* error) {
  if (argv.size() < 2) {
    *error = "Internal error.";
    return false;
  }
  const Repo* repo = catalog.repo(argv[1]);
  if (repo == nullptr) {
    *error = "The catalog names an unknown repository.";
    return false;
  }
  if (argv.size() >= 3 && argv[2] != repo->sources_path) {
    *error = "The repository path does not match the catalog.";
    return false;
  }
  if (!valid_sources_path(repo->sources_path) || !valid_keyring_path(repo->signed_by)) {
    *error = "The catalog repository path is not valid.";
    return false;
  }
  if (!g_file_test(repo->signed_by.c_str(), G_FILE_TEST_IS_REGULAR)) {
    *error = "The signing key was not downloaded.";
    return false;
  }
  const std::string text = deb822_sources(*repo);
  if (text.empty()) {
    *error = "The catalog repository entry is not valid.";
    return false;
  }
  if (text.find("trusted") != std::string::npos || text.find("apt-key") != std::string::npos) {
    *error = "Refusing to write an unsigned repository.";
    return false;
  }
  g_mkdir_with_parents("/etc/apt/sources.list.d", 0755);
  g_mkdir_with_parents("/usr/share/keyrings", 0755);
  if (!write_file_atomic(repo->sources_path, text, error)) {
    return false;
  }
  emit_log("Wrote " + repo->sources_path);
  return true;
}

bool g_force_update = false;
bool g_added_vendor = false;

bool run_update(int step, int total, std::string* error) {
  if (!g_force_update && !g_added_vendor && apt_lists_are_fresh(3600)) {
    emit_log("Package lists were updated recently; skipping apt-get update.");
    return true;
  }
  const CommandOutput result = run_apt({"apt-get", "update"}, true, step, total);
  if (result.spawn_error == "Cancelled.") {
    *error = result.spawn_error;
    return false;
  }
  const std::string net = repository_fetch_error(result.out);
  if (!net.empty()) {
    *error = net;
    return false;
  }
  if (!result.spawn_error.empty() || result.code != 0) {
    *error = apt_failure(result);
    return false;
  }
  write_apt_lists_stamp();
  return true;
}

bool run_autoremove(int step, int total, std::string* error) {
  const CommandOutput preview = run_apt({"apt-get", "-s", "autoremove"}, false, step, total);
  if (preview.spawn_error == "Cancelled.") {
    *error = preview.spawn_error;
    return false;
  }
  if (preview.code != 0 || !preview.spawn_error.empty()) {
    emit_log("Skipped cleanup; apt could not say what it would remove.");
    return true;
  }
  std::string why;
  if (!refuse_removals(preview.out, &why)) {
    emit_log("Skipped cleanup because it would remove packages the system needs.");
    emit_log(why);
    return true;
  }
  const std::vector<std::string> extra = parse_removed_packages(preview.out);
  if (extra.empty()) {
    emit_log("No unused packages to remove.");
    return true;
  }
  emit_log("Removing unused packages: " + join(extra, ", "));
  return run_live_apt({"apt-get", "autoremove", "-y"}, step, total, error);
}

bool run_install(const App& app, bool from_deb, int step, int total, std::string* error) {
  std::vector<std::string> targets = app.packages;
  if (from_deb) {
    if (app.source != SourceType::VendorDeb) {
      *error = "This program is not installed from a downloaded package.";
      return false;
    }
    const std::string deb = cache_deb_path(app.id);
    std::string name_error;
    if (!deb_name_matches(deb, app, &name_error)) {
      *error = name_error;
      return false;
    }
    targets = {deb};
  }
  if (!check_install(targets, error)) {
    return false;
  }
  std::vector<std::string> live = {"apt-get", "install", "-y"};
  live.insert(live.end(), targets.begin(), targets.end());
  return run_live_apt(live, step, total, error);
}

bool run_remove(const App& app, int step, int total, std::string* error) {
  if (!check_remove(app.packages, error)) {
    return false;
  }
  std::vector<std::string> live = {"apt-get", "remove", "-y"};
  live.insert(live.end(), app.packages.begin(), app.packages.end());
  return run_live_apt(live, step, total, error);
}

bool run_configure(std::string* error) {
  g_dpkg_started = 1;
  emit_raw("PHASE dpkg");
  emit_log("dpkg --configure -a");
  StreamOptions opt;
  opt.timeout_sec = 2700;
  StreamHandlers handlers;
  handlers.on_log = [](const std::string& line) { emit_log(line); };
  const CommandOutput result = stream_command({"dpkg", "--configure", "-a"}, opt, handlers);
  if (!result.spawn_error.empty() || result.code != 0) {
    *error = result.spawn_error.empty() ? "dpkg could not finish configuring packages." : result.spawn_error;
    if (result.spawn_error.empty()) {
      const std::string line = last_useful_line(result.out);
      if (!line.empty()) {
        *error = line;
      }
    }
    return false;
  }
  return true;
}

bool file_owned_by(const std::string& path, std::string* owner) {
  const CommandOutput got = capture_command({"dpkg-query", "-S", path});
  if (got.code != 0 || got.out.empty()) {
    return false;
  }
  std::string line = got.out;
  const auto nl = line.find('\n');
  if (nl != std::string::npos) {
    line = line.substr(0, nl);
  }
  const auto colon = line.rfind(": ");
  if (colon == std::string::npos) {
    return false;
  }
  std::string name = line.substr(0, colon);
  const auto arch = name.find(':');
  if (arch != std::string::npos) {
    name = name.substr(0, arch);
  }
  *owner = name;
  return valid_package_name(name);
}

bool drop_one(const std::string& path, bool (*valid)(const std::string&), const App& app) {
  if (path.empty()) {
    return true;
  }
  if (valid == nullptr || !valid(path)) {
    emit_log("Refusing to remove an unexpected path.");
    return false;
  }
  struct stat st;
  if (::lstat(path.c_str(), &st) != 0) {
    emit_log("Already gone: " + path);
    return true;
  }
  if (S_ISLNK(st.st_mode) || !S_ISREG(st.st_mode)) {
    emit_log("Left in place (not a regular file): " + path);
    return true;
  }
  std::string owner;
  if (file_owned_by(path, &owner)) {
    bool ours = false;
    for (const auto& pkg : app.packages) {
      if (pkg == owner) {
        ours = true;
      }
    }
    if (!ours) {
      emit_log("Left " + path + " in place; it belongs to " + owner + ".");
      return true;
    }
  }
  if (::unlink(path.c_str()) != 0) {
    emit_log("Could not remove " + path + ".");
    return false;
  }
  emit_log("Removed " + path);
  return true;
}

bool execute_pin(const Catalog& catalog, const std::string& repo_id, std::string* error) {
  const Repo* repo = catalog.repo(repo_id);
  if (repo == nullptr) {
    *error = "The catalog names an unknown repository.";
    return false;
  }
  const std::string path = preferences_path_for(repo->id);
  if (!valid_preferences_path(path)) {
    *error = "The catalog pin path is not valid.";
    return false;
  }
  const std::string text = apt_pin_text(repo->origin, repo->suites, repo->pin_packages);
  if (text.empty()) {
    *error = "The catalog pin is not valid.";
    return false;
  }
  g_mkdir_with_parents("/etc/apt/preferences.d", 0755);
  if (!write_file_atomic(path, text, error)) {
    return false;
  }
  emit_log("Wrote " + path);
  return true;
}

bool execute_drop(const App& app, const Catalog& catalog, std::string* error) {
  bool ok = true;
  if (app.source == SourceType::VendorRepo) {
    const Repo* repo = catalog.repo(app.repo_id);
    if (repo == nullptr || repo->preconfigured) {
      emit_log("The repository ships with LCOS and was left in place.");
      return true;
    }
    ok = drop_one(repo->sources_path, valid_sources_path, app) && ok;
    ok = drop_one(repo->signed_by, valid_keyring_path, app) && ok;
    ok = drop_one(preferences_path_for(repo->id), valid_preferences_path, app) && ok;
  } else if (app.source == SourceType::VendorDeb) {
    if (!app.adds_repo.empty()) {
      const bool list = valid_apt_list_path(app.adds_repo);
      const bool sources = valid_sources_path(app.adds_repo);
      if (!list && !sources) {
        *error = "The catalog repository path is not valid.";
        return false;
      }
      ok = drop_one(app.adds_repo, list ? valid_apt_list_path : valid_sources_path, app) && ok;
    }
    if (!app.adds_key.empty()) {
      ok = drop_one(app.adds_key, valid_keyring_path, app) && ok;
    }
  }
  if (!ok && error->empty()) {
    *error = "Could not remove the vendor apt source.";
  }
  return ok;
}

int execute_plan(const Plan& plan, const App& app, const Catalog& catalog) {
  const int total = static_cast<int>(plan.steps.size());
  VendorFileRollback vendor_rollback;
  auto rollback_vendor_files = [&]() {
    for (const auto& removed : vendor_rollback.rollback()) {
      emit_log("Rolled back " + removed);
    }
  };
  int index = 0;
  for (const auto& step : plan.steps) {
    ++index;
    emit_step(index, total, step.summary);
    emit_progress(total == 0 ? 0 : static_cast<double>(index - 1) / static_cast<double>(total));
    if (stop_requested()) {
      rollback_vendor_files();
      emit_error("Cancelled.");
      return 1;
    }
    std::string error;
    bool ok = false;
    switch (step.kind) {
      case StepKind::Note:
        emit_log(step.summary);
        ok = true;
        break;
      case StepKind::AptUpdate:
        ok = run_update(index, total, &error);
        break;
      case StepKind::AptInstall:
        vendor_rollback.disarm();
        ok = run_install(app, false, index, total, &error);
        break;
      case StepKind::AptInstallDeb:
        vendor_rollback.disarm();
        ok = run_install(app, true, index, total, &error);
        break;
      case StepKind::AptRemoveCheck:
        ok = check_remove(app.packages, &error);
        if (ok) {
          emit_log("Nothing essential, required or protected would be removed.");
        }
        break;
      case StepKind::AptRemove:
        ok = run_remove(app, index, total, &error);
        break;
      case StepKind::AptAutoremove:
        ok = run_autoremove(index, total, &error);
        break;
      case StepKind::AptConfigure:
        ok = run_configure(&error);
        break;
      case StepKind::Fetch: {
        std::string created_path;
        bool was_absent = false;
        if (app.source == SourceType::VendorRepo && step.argv.size() == 3) {
          created_path = step.argv[2];
          was_absent = vendor_rollback.note_before_write(created_path);
        }
        ok = execute_fetch(step.argv, app, catalog, &error);
        if (ok && was_absent) {
          vendor_rollback.commit_created(created_path, true);
        }
        break;
      }
      case StepKind::WriteSources: {
        std::string created_path;
        bool was_absent = false;
        if (step.argv.size() >= 2) {
          const Repo* repo = catalog.repo(step.argv[1]);
          if (repo != nullptr) {
            created_path = repo->sources_path;
            was_absent = vendor_rollback.note_before_write(created_path);
          }
        }
        ok = execute_sources(step.argv, catalog, &error);
        if (ok) {
          g_added_vendor = true;
          if (was_absent) {
            vendor_rollback.commit_created(created_path, true);
          }
        }
        break;
      }
      case StepKind::WritePin: {
        std::string created_path;
        bool was_absent = false;
        if (step.argv.size() >= 2) {
          const Repo* repo = catalog.repo(step.argv[1]);
          if (repo != nullptr) {
            created_path = preferences_path_for(repo->id);
            was_absent = vendor_rollback.note_before_write(created_path);
          }
        }
        ok = step.argv.size() >= 2 && execute_pin(catalog, step.argv[1], &error);
        if (step.argv.size() < 2) {
          error = "Internal error.";
        } else if (ok && was_absent) {
          vendor_rollback.commit_created(created_path, true);
        }
        break;
      }
      case StepKind::DropVendor:
        ok = execute_drop(app, catalog, &error);
        break;
    }
    if (!ok) {
      rollback_vendor_files();
      if (error.empty()) {
        error = "The change failed. Nothing further was done.";
      }
      emit_error(error);
      return 1;
    }
    emit_progress(total == 0 ? 1 : static_cast<double>(index) / static_cast<double>(total));
  }
  emit_raw("OK");
  return 0;
}

}  // namespace sc
}  // namespace lcos

int main(int argc, char* argv[]) {
  std::setvbuf(stdout, nullptr, _IOLBF, 0);
  ::setenv("LC_ALL", "C", 1);
  ::setenv("LANG", "C", 1);
  ::setenv("LANGUAGE", "C", 1);
  std::setlocale(LC_ALL, "C");
  ::setenv("DEBIAN_FRONTEND", "noninteractive", 1);
  ::setenv("APT_LISTCHANGES_FRONTEND", "none", 1);
  ::setenv("NEEDRESTART_MODE", "a", 1);
  lcos::sc::install_helper_signals();
  const bool recover = argc == 2 && std::strcmp(argv[1], "recover") == 0;
  const bool update = argc == 2 && std::strcmp(argv[1], "update") == 0;
  const bool install = argc == 3 && std::strcmp(argv[1], "install") == 0;
  const bool remove = (argc == 3 || argc == 4) && std::strcmp(argv[1], "remove") == 0;
  const bool no_autoremove = argc == 4 && std::strcmp(argv[3], "no-autoremove") == 0;
  if (update) {
    if (::geteuid() != 0) {
      lcos::sc::emit_error("This program must be started as root, through pkexec.");
      return 1;
    }
    std::string error;
    lcos::sc::g_force_update = true;
    lcos::sc::emit_raw("STEP 1/1 Refresh the package lists");
    if (!lcos::sc::run_update(1, 1, &error)) {
      lcos::sc::emit_error(error.empty() ? "Could not refresh the package lists." : error);
      return 1;
    }
    lcos::sc::emit_raw("OK");
    return 0;
  }
  if (recover) {
    if (::geteuid() != 0) {
      lcos::sc::emit_error("This program must be started as root, through pkexec.");
      return 1;
    }
    std::string error;
    lcos::sc::emit_raw("STEP 1/1 Finish configuring unpacked packages");
    if (!lcos::sc::run_configure(&error)) {
      lcos::sc::emit_error(error.empty() ? "dpkg could not finish configuring packages." : error);
      return 1;
    }
    lcos::sc::emit_raw("OK");
    return 0;
  }
  if ((!install && !remove) || (argc == 4 && !no_autoremove)) {
    std::fprintf(stderr, "usage: %s install|remove <app-id> [no-autoremove]\n", argv[0]);
    std::fprintf(stderr, "       %s update|recover\n", argv[0]);
    return 2;
  }
  if (::geteuid() != 0) {
    lcos::sc::emit_error("This program must be started as root, through pkexec.");
    return 1;
  }
  if (!lcos::sc::valid_app_id(argv[2])) {
    lcos::sc::emit_error("That program is not in the catalog.");
    return 4;
  }
  std::string error;
  const std::string path = lcos::sc::find_catalog(&error);
  if (path.empty()) {
    lcos::sc::emit_error(error.empty() ? "The software catalog is missing." : error);
    return 3;
  }
  lcos::sc::Catalog catalog;
  if (!catalog.load(path, &error)) {
    lcos::sc::emit_error(error.empty() ? "The software catalog could not be read." : error);
    return 3;
  }
  const lcos::sc::App* app = catalog.find(argv[2]);
  if (app == nullptr) {
    lcos::sc::emit_error("That program is not in the catalog.");
    return 4;
  }
  const lcos::sc::Plan plan = install ? lcos::sc::plan_install(*app, catalog)
                                      : lcos::sc::plan_remove(*app, catalog, !no_autoremove);
  if (!plan.allowed) {
    lcos::sc::emit_error(plan.refusal.empty() ? "Software Install-inator will not change that program."
                                              : plan.refusal);
    return 5;
  }
  if (!lcos::sc::packages_ok(*app, &error)) {
    lcos::sc::emit_error(error);
    return 5;
  }
  return lcos::sc::execute_plan(plan, *app, catalog);
}
