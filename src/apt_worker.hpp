// SPDX-License-Identifier: GPL-3.0-or-later
//
// Runs apt-cache and apt-get -s off the UI thread. Results wait in a
// queue; the window drains them from a Glib::Dispatcher on the main loop.

#pragma once

#include "aptinfo.hpp"

#include <atomic>
#include <condition_variable>
#include <cstdint>
#include <deque>
#include <functional>
#include <memory>
#include <mutex>
#include <string>
#include <thread>
#include <vector>

namespace lcos {
namespace sc {

enum class AptJobKind { Facts, Autoremove };

struct AptJobResult {
  AptJobKind kind = AptJobKind::Facts;
  std::uint64_t gen = 0;
  std::string app_id;
  Candidate candidate;
  TransactionSize size;
  std::vector<std::string> extras;
};

class AptWorker {
 public:
  AptWorker();
  ~AptWorker();

  AptWorker(const AptWorker&) = delete;
  AptWorker& operator=(const AptWorker&) = delete;

  void set_notify(std::function<void()> notify);
  // Stop the worker thread and drop the notify callback before the window dies.
  void shutdown();
  // user jobs run before background warming.
  void request_facts(std::uint64_t gen, const std::string& app_id,
                     const std::vector<std::string>& packages, bool user = true);
  void request_autoremove(std::uint64_t gen, const std::string& app_id,
                          const std::vector<std::string>& packages);
  void warm_facts(const std::string& app_id, const std::vector<std::string>& packages);
  bool pop_result(AptJobResult* out);

 private:
  struct Job {
    AptJobKind kind = AptJobKind::Facts;
    std::uint64_t gen = 0;
    std::string app_id;
    std::vector<std::string> packages;
    bool user = true;
  };

  void loop();

  std::function<void()> notify_;
  std::mutex mu_;
  std::condition_variable cv_;
  std::deque<Job> user_jobs_;
  std::deque<Job> warm_jobs_;
  std::deque<AptJobResult> results_;
  bool stop_ = false;
  std::shared_ptr<std::atomic<bool>> alive_{std::make_shared<std::atomic<bool>>(true)};
  std::thread thread_;
};

}  // namespace sc
}  // namespace lcos
