// SPDX-License-Identifier: GPL-3.0-or-later

#include "apt_worker.hpp"

#include <atomic>
#include <chrono>
#include <cstdio>
#include <string>
#include <thread>

namespace {

int failures = 0;

void check(bool ok, const std::string& what) {
  if (!ok) {
    ++failures;
    std::fprintf(stderr, "FAIL: %s\n", what.c_str());
  }
}

}  // namespace

int main() {
  using namespace lcos::sc;

  {
    AptWorker worker;
    std::atomic<int> notes{0};
    worker.set_notify([&] { notes.fetch_add(1); });
    worker.shutdown();
    const int after = notes.load();
    std::this_thread::sleep_for(std::chrono::milliseconds(50));
    check(notes.load() == after, "shutdown stops further notify callbacks");
    worker.set_notify([&] { notes.fetch_add(1); });
    worker.warm_facts("htop", {"htop"});
    std::this_thread::sleep_for(std::chrono::milliseconds(50));
    check(notes.load() == after, "jobs after shutdown do not notify");
  }

  {
    std::atomic<int> notes{0};
    {
      AptWorker worker;
      worker.set_notify([&] { notes.fetch_add(1); });
      worker.request_facts(1, "htop", {"htop"}, true);
      std::this_thread::sleep_for(std::chrono::milliseconds(20));
    }
    const int after = notes.load();
    std::this_thread::sleep_for(std::chrono::milliseconds(80));
    check(notes.load() == after, "destructor joins the worker before notify can fire");
  }

  if (failures == 0) {
    std::printf("worker tests: ok\n");
  }
  return failures == 0 ? 0 : 1;
}
