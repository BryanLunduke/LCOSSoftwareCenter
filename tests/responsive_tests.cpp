// SPDX-License-Identifier: GPL-3.0-or-later

#include "aptcache.hpp"
#include "aptrate.hpp"
#include "aptstamp.hpp"
#include "navhistory.hpp"
#include "safety.hpp"
#include "txqueue.hpp"

#include <cstdio>
#include <fstream>
#include <string>
#include <sys/stat.h>
#include <unistd.h>
#include <utime.h>

namespace {

int failures = 0;

void check(bool ok, const std::string& what) {
  if (!ok) {
    ++failures;
    std::fprintf(stderr, "FAIL: %s\n", what.c_str());
  }
}

std::string make_temp_dir() {
  char tmpl[] = "/tmp/lcos-sc-resp-XXXXXX";
  char* dir = ::mkdtemp(tmpl);
  return dir != nullptr ? std::string(dir) : std::string();
}

bool write_file(const std::string& path, const std::string& text) {
  std::ofstream out(path);
  out << text;
  return static_cast<bool>(out);
}

bool set_mtime(const std::string& path, time_t when) {
  utimbuf times;
  times.actime = when;
  times.modtime = when;
  return ::utime(path.c_str(), &times) == 0;
}

}  // namespace

int main() {
  using namespace lcos::sc;

  const std::string root = make_temp_dir();
  check(!root.empty(), "temp dir");
  const std::string lists = root + "/lists";
  const std::string status = root + "/status";
  check(::mkdir(lists.c_str(), 0755) == 0, "lists dir");
  check(write_file(status, "Package: demo\n"), "status file");
  const std::string stamp = root + "/lists-updated";
  check(!apt_lists_are_fresh(3600, lists, 1'700'000'000, stamp), "empty lists are not fresh");

  const std::string index = lists + "/example_Packages";
  check(write_file(index, "Package: demo\n"), "lists file");
  const time_t now = 1'700'000'000;
  check(set_mtime(index, now - 120), "fresh list mtime");
  check(!apt_lists_are_fresh(3600, lists, now, stamp), "lists without a success stamp are not fresh");
  check(write_file(stamp, "ok\n"), "stamp file");
  check(set_mtime(stamp, now - 120), "fresh stamp");
  check(apt_lists_are_fresh(3600, lists, now, stamp), "a recent success stamp is fresh");
  check(set_mtime(index, now - 10), "one newer list file");
  check(set_mtime(stamp, now - 7200), "stale stamp");
  check(!apt_lists_are_fresh(3600, lists, now, stamp),
        "a newer list file does not hide a stale success stamp");
  check(set_mtime(stamp, now - 7200), "stale stamp again");
  check(!apt_lists_are_fresh(3600, lists, now, stamp), "lists older than an hour are stale");

  AptResultCache cache;
  cache.set_paths(lists, status);
  Candidate candidate;
  candidate.known = true;
  candidate.version = "1.0";
  cache.store_candidate("demo", candidate);
  Candidate got;
  check(cache.lookup_candidate("demo", &got) && got.version == "1.0", "cache stores a candidate");

  TransactionSize size;
  size.known = true;
  size.download_bytes = 42;
  cache.store_install("demo", size);
  TransactionSize size_got;
  check(cache.lookup_install("demo", &size_got) && size_got.download_bytes == 42,
        "cache stores an install size");

  cache.store_autoremove("demo", {"libfoo"});
  std::vector<std::string> extras;
  check(cache.lookup_autoremove("demo", &extras) && extras.size() == 1 && extras[0] == "libfoo",
        "cache stores autoremove extras");

  check(set_mtime(index, now - 10), "touch lists");
  check(set_mtime(status, now - 10), "touch status");
  Candidate stale;
  check(!cache.lookup_candidate("demo", &stale), "lists mtime change invalidates the cache");
  check(!cache.lookup_install("demo", &size_got), "install cache invalidates with the lists");

  cache.store_candidate("demo", candidate);
  check(write_file(status, "Package: demo\nStatus: install ok installed\n"), "rewrite status");
  check(set_mtime(status, now), "new status mtime");
  check(!cache.lookup_candidate("demo", &stale), "dpkg status mtime change invalidates the cache");

  PageHistory history;
  history.navigate("home");
  history.search_typed("c");
  check(history.current() == "search:c", "first search opens a search page");
  check(history.back_stack().size() == 1 && history.back_stack().back() == "home",
        "first search records the previous page once");
  history.search_typed("cm");
  history.search_typed("cma");
  history.search_typed("cmat");
  check(history.current() == "search:cmat", "later keystrokes replace the search key");
  check(history.back_stack().size() == 1, "search typing does not push Back history");
  history.back();
  check(history.current() == "home", "Back from search returns to the page before search");
  history.navigate("cat:office");
  history.search_typed("libre");
  check(history.back_stack().size() == 2, "a new search from a category records that category");
  history.search_typed("libreoffice");
  check(history.back_stack().size() == 2, "more typing still does not grow Back history");

  TxQueue queue;
  check(queue.empty(), "queue starts empty");
  check(queue.enqueue("cmatrix", true), "queue first install");
  check(!queue.enqueue("cmatrix", true), "duplicate queue entry refused");
  check(queue.enqueue("htop", true), "queue second install");
  check(queue.contains("cmatrix") && queue.size() == 2, "queued state is visible");
  TxRequest first;
  check(queue.dequeue(&first) && first.app_id == "cmatrix" && first.install, "queue is FIFO");
  check(!queue.contains("cmatrix") && queue.contains("htop"), "dequeued app leaves the queue");
  TxRequest second;
  check(queue.dequeue(&second) && second.app_id == "htop", "second queued install");
  check(queue.empty(), "queue drains");

  const AptRate speed = parse_apt_rate("Retrieving file 1 of 2 (1,234 kB/s 18s)");
  check(speed.have_speed && speed.bytes_per_sec > 1.2e6 && speed.bytes_per_sec < 1.3e6,
        "status line speed");
  check(speed.have_eta && speed.eta_sec == 18, "status line eta");
  const AptRate mega = parse_apt_rate("Fetched 12.0 MB in 4s (3.0 MB/s)");
  check(mega.have_speed && mega.bytes_per_sec > 2.9e6 && mega.bytes_per_sec < 3.1e6, "log MB/s");
  const AptRate helper = parse_apt_rate("2500000 9");
  check(helper.have_speed && helper.bytes_per_sec == 2500000 && helper.have_eta && helper.eta_sec == 9,
        "helper RATE payload");
  const AptRate mins = parse_apt_rate("2.0 MB/s 1min 5s");
  check(mins.have_eta && mins.eta_sec == 65, "minute eta");
  check(format_apt_rate(speed).find("/s") != std::string::npos, "speed caption");
  check(format_progress_caption(0.62, speed).find("62%") == 0, "progress caption starts with percent");
  check(format_progress_caption(0.62, speed).find("18s left") != std::string::npos,
        "progress caption includes eta");

  const HelperLine rate_line = parse_helper_line("RATE 1500000 12");
  check(rate_line.kind == HelperLineKind::Rate && rate_line.rate_bps > 1499999 &&
            rate_line.eta_sec == 12,
        "helper RATE line");

  ::unlink(index.c_str());
  ::unlink(stamp.c_str());
  ::unlink(status.c_str());
  ::rmdir(lists.c_str());
  ::rmdir(root.c_str());

  if (failures == 0) {
    std::printf("responsive tests: ok\n");
  }
  return failures == 0 ? 0 : 1;
}
