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

#include "catalog.hpp"
#include "plan.hpp"
#include "process.hpp"
#include "safety.hpp"

#include <glib.h>

#include <cerrno>
#include <cstdio>
#include <cstring>
#include <string>
#include <unistd.h>
#include <vector>

#include <fcntl.h>
#include <sys/stat.h>

namespace lcos {
namespace sc {

void emit_raw(const std::string& line) {
  std::fputs(line.c_str(), stdout);
  std::fputc('\n', stdout);
  std::fflush(stdout);
}

void emit_log(const std::string& line) {
  std::string clean;
  clean.reserve(line.size() + 4);
  clean += "LOG ";
  for (char c : line) {
    clean.push_back(c == '\n' || c == '\r' ? ' ' : c);
  }
  emit_raw(clean);
}

void emit_error(const std::string& message) {
  std::string clean = "ERROR ";
  for (char c : message) {
    clean.push_back(c == '\n' || c == '\r' ? ' ' : c);
  }
  emit_raw(clean);
  std::fprintf(stderr, "%s\n", message.c_str());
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
  };
  for (size_t i = 1; i < argv.size(); ++i) {
    out.push_back(argv[i]);
  }
  return out;
}

CommandOutput run_apt(const std::vector<std::string>& argv, bool stream, int step, int total) {
  StreamOptions opt;
  opt.apt_status_fd = true;
  const bool simulate = has_arg(argv, "-s");
  opt.timeout_sec = simulate ? 180 : 2700;
  StreamHandlers handlers;
  if (stream) {
    emit_log("# " + shell_quote_argv(argv));
    handlers.on_log = [](const std::string& line) { emit_log(line); };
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

bool looks_like_key(const std::string& path) {
  const int fd = ::open(path.c_str(), O_RDONLY | O_NOFOLLOW);
  if (fd < 0) {
    return false;
  }
  char buf[96];
  const ssize_t n = ::read(fd, buf, sizeof buf);
  ::close(fd);
  if (n < 16) {
    return false;
  }
  const std::string head(buf, buf + n);
  if (head.find('<') != std::string::npos || head.find("Not Found") != std::string::npos) {
    return false;
  }
  if (head.find("BEGIN PGP") != std::string::npos) {
    return true;
  }
  for (ssize_t i = 0; i < n; ++i) {
    const unsigned char c = static_cast<unsigned char>(buf[i]);
    if (c == 0 || c < 9) {
      return true;
    }
  }
  return false;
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

bool download(const std::string& url, const std::string& dest, long max_bytes, int timeout_sec,
              std::string* error) {
  if (!valid_https_url(url)) {
    *error = "The catalog URL is not a plain https address.";
    return false;
  }
  const auto slash = dest.rfind('/');
  if (slash == std::string::npos) {
    *error = "Internal error.";
    return false;
  }
  g_mkdir_with_parents(dest.substr(0, slash).c_str(), 0755);
  const std::string tmp = dest + ".partial";
  ::unlink(tmp.c_str());
  std::vector<std::string> argv = {
      "curl",
      "--proto",
      "=https",
      "--proto-redir",
      "=https",
      "--tlsv1.2",
      "--fail",
      "--location",
      "--silent",
      "--show-error",
      "--retry",
      "3",
      "--retry-delay",
      "2",
      "--max-time",
      std::to_string(timeout_sec),
      "--max-filesize",
      std::to_string(max_bytes),
      "--output",
      tmp,
      url,
  };
  emit_log("Downloading " + url);
  StreamOptions opt;
  opt.timeout_sec = timeout_sec + 30;
  const CommandOutput result =
      stream_command(argv, opt, StreamHandlers{[](const std::string& line) { emit_log(line); }, {}});
  struct stat st;
  if (result.code != 0 || result.spawn_error.size() != 0 || ::lstat(tmp.c_str(), &st) != 0 ||
      !S_ISREG(st.st_mode) || st.st_size <= 0 || st.st_size > max_bytes) {
    ::unlink(tmp.c_str());
    *error = "Could not download from " + host_of(url) + ".";
    if (!result.spawn_error.empty()) {
      *error += " " + result.spawn_error;
    } else {
      const std::string line = last_useful_line(result.out);
      if (!line.empty()) {
        *error += " " + line;
      }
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

bool root_catalog(const std::string& path, std::string* error) {
  struct stat st;
  if (::lstat(path.c_str(), &st) != 0) {
    *error = "The software catalog is missing.";
    return false;
  }
  if (S_ISLNK(st.st_mode) || !S_ISREG(st.st_mode)) {
    *error = "The software catalog must be a regular file owned by root.";
    return false;
  }
  if (st.st_uid != 0 || (st.st_mode & (S_IWGRP | S_IWOTH)) != 0) {
    *error = "The software catalog must be owned by root and not writable by other users.";
    return false;
  }
  return true;
}

std::string find_catalog(std::string* error) {
  const std::string installed = std::string(LCOS_SC_DATADIR) + "/catalog.ini";
  if (g_file_test(installed.c_str(), G_FILE_TEST_EXISTS)) {
    if (!root_catalog(installed, error)) {
      return {};
    }
    return installed;
  }
  const std::string source = std::string(LCOS_SC_SOURCE_DATADIR) + "/catalog.ini";
  struct stat st;
  if (::lstat(source.c_str(), &st) != 0 || S_ISLNK(st.st_mode) || !S_ISREG(st.st_mode)) {
    *error = "The software catalog is missing.";
    return {};
  }
  emit_log("Using the build-tree catalog.");
  return source;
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
    if (!download(url, dest, 512L * 1024L * 1024L, 1800, error)) {
      return false;
    }
    if (!deb_name_matches(dest, app, error)) {
      ::unlink(dest.c_str());
      return false;
    }
    return true;
  }
  if (app.source == SourceType::VendorRepo) {
    const Repo* repo = catalog.repo(app.repo_id);
    if (repo != nullptr && url == repo->key_url && dest == repo->signed_by &&
        valid_keyring_path(dest)) {
      if (!download(url, dest, 2L * 1024L * 1024L, 120, error)) {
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

bool execute_apt(const std::vector<std::string>& argv, const App& app, int step, int total,
                 std::string* error) {
  if (has_arg(argv, "purge") || has_arg(argv, "--purge")) {
    *error = "The Software Center never purges a package.";
    return false;
  }
  if (has_arg(argv, "update")) {
    return run_live_apt({"apt-get", "update"}, step, total, error);
  }
  if (has_arg(argv, "autoremove")) {
    std::vector<std::string> sim = {"apt-get", "-s", "autoremove"};
    const CommandOutput preview = run_apt(sim, false, step, total);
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
    return run_live_apt({"apt-get", "autoremove", "-y"}, step, total, error);
  }
  if (has_arg(argv, "remove")) {
    if (!check_remove(app.packages, error)) {
      return false;
    }
    if (has_arg(argv, "-s")) {
      emit_log("Nothing essential, required or protected would be removed.");
      return true;
    }
    std::vector<std::string> live = {"apt-get", "remove", "-y"};
    live.insert(live.end(), app.packages.begin(), app.packages.end());
    return run_live_apt(live, step, total, error);
  }
  if (has_arg(argv, "install")) {
    std::vector<std::string> targets = app.packages;
    const std::string deb = cache_deb_path(app.id);
    bool uses_deb = false;
    for (const auto& arg : argv) {
      if (arg == deb) {
        uses_deb = true;
      } else if (!arg.empty() && arg[0] == '/' && arg != deb) {
        *error = "Refusing to install an unexpected file.";
        return false;
      }
    }
    if (uses_deb) {
      if (app.source != SourceType::VendorDeb) {
        *error = "This program is not installed from a downloaded package.";
        return false;
      }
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
  *error = "Refusing an unexpected apt-get action.";
  return false;
}

int execute_plan(const Plan& plan, const App& app, const Catalog& catalog) {
  const int total = static_cast<int>(plan.steps.size());
  int index = 0;
  for (const auto& step : plan.steps) {
    ++index;
    emit_step(index, total, step.summary);
    emit_progress(total == 0 ? 0 : static_cast<double>(index - 1) / static_cast<double>(total));
    std::string error;
    bool ok = false;
    if (step.argv.empty()) {
      emit_log(step.summary);
      ok = true;
    } else if (step.argv[0] == "apt-get") {
      ok = execute_apt(step.argv, app, index, total, &error);
    } else if (step.argv[0] == "lcos-sc-fetch") {
      ok = execute_fetch(step.argv, app, catalog, &error);
    } else if (step.argv[0] == "lcos-sc-write-sources") {
      ok = execute_sources(step.argv, catalog, &error);
    } else if (step.argv[0] == "dpkg") {
      error = "The Software Center does not enable another processor architecture. "
              "Steam asks for its 32-bit libraries itself, the first time it starts.";
    } else {
      error = "Internal error: unknown action.";
    }
    if (!ok) {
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
  ::setenv("DEBIAN_FRONTEND", "noninteractive", 1);
  ::setenv("APT_LISTCHANGES_FRONTEND", "none", 1);
  ::setenv("NEEDRESTART_MODE", "a", 1);
  if (argc != 3 || (std::strcmp(argv[1], "install") != 0 && std::strcmp(argv[1], "remove") != 0)) {
    std::fprintf(stderr, "usage: %s install|remove <app-id>\n", argv[0]);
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
  const bool install = std::strcmp(argv[1], "install") == 0;
  const lcos::sc::Plan plan =
      install ? lcos::sc::plan_install(*app, catalog) : lcos::sc::plan_remove(*app);
  if (!plan.allowed) {
    lcos::sc::emit_error(plan.refusal.empty() ? "The Software Center will not change that program."
                                              : plan.refusal);
    return 5;
  }
  if (!lcos::sc::packages_ok(*app, &error)) {
    lcos::sc::emit_error(error);
    return 5;
  }
  return lcos::sc::execute_plan(plan, *app, catalog);
}
