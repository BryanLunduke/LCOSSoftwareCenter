// SPDX-License-Identifier: GPL-3.0-or-later

#include "apt_worker.hpp"

namespace lcos {
namespace sc {

AptWorker::AptWorker() : thread_([this] { loop(); }) {}

AptWorker::~AptWorker() { shutdown(); }

void AptWorker::shutdown() {
  if (alive_) {
    alive_->store(false);
  }
  {
    std::lock_guard<std::mutex> lock(mu_);
    stop_ = true;
    notify_ = {};
    user_jobs_.clear();
    warm_jobs_.clear();
  }
  cv_.notify_all();
  if (thread_.joinable()) {
    thread_.join();
  }
}

void AptWorker::set_notify(std::function<void()> notify) {
  std::lock_guard<std::mutex> lock(mu_);
  notify_ = std::move(notify);
}

void AptWorker::request_facts(std::uint64_t gen, const std::string& app_id,
                              const std::vector<std::string>& packages, bool user) {
  Job job;
  job.kind = AptJobKind::Facts;
  job.gen = gen;
  job.app_id = app_id;
  job.packages = packages;
  job.user = user;
  {
    std::lock_guard<std::mutex> lock(mu_);
    if (user) {
      user_jobs_.push_back(std::move(job));
    } else {
      warm_jobs_.push_back(std::move(job));
    }
  }
  cv_.notify_one();
}

void AptWorker::request_autoremove(std::uint64_t gen, const std::string& app_id,
                                   const std::vector<std::string>& packages) {
  Job job;
  job.kind = AptJobKind::Autoremove;
  job.gen = gen;
  job.app_id = app_id;
  job.packages = packages;
  job.user = true;
  {
    std::lock_guard<std::mutex> lock(mu_);
    user_jobs_.push_back(std::move(job));
  }
  cv_.notify_one();
}

void AptWorker::warm_facts(const std::string& app_id, const std::vector<std::string>& packages) {
  request_facts(0, app_id, packages, false);
}

bool AptWorker::pop_result(AptJobResult* out) {
  std::lock_guard<std::mutex> lock(mu_);
  if (results_.empty()) {
    return false;
  }
  if (out != nullptr) {
    *out = results_.front();
  }
  results_.pop_front();
  return true;
}

void AptWorker::loop() {
  while (true) {
    Job job;
    std::function<void()> notify;
    std::shared_ptr<std::atomic<bool>> alive;
    {
      std::unique_lock<std::mutex> lock(mu_);
      cv_.wait(lock, [this] { return stop_ || !user_jobs_.empty() || !warm_jobs_.empty(); });
      if (stop_) {
        return;
      }
      if (!user_jobs_.empty()) {
        job = std::move(user_jobs_.front());
        user_jobs_.pop_front();
      } else {
        job = std::move(warm_jobs_.front());
        warm_jobs_.pop_front();
        // Drop a warm job the user is already waiting on; the user job
        // will fill the cache.
        bool skip = false;
        for (const auto& pending : user_jobs_) {
          if (pending.app_id == job.app_id && pending.kind == job.kind) {
            skip = true;
            break;
          }
        }
        if (skip) {
          continue;
        }
      }
    }

    AptJobResult result;
    result.kind = job.kind;
    result.gen = job.gen;
    result.app_id = job.app_id;
    if (job.kind == AptJobKind::Facts) {
      result.candidate = apt_candidate(job.packages);
      result.size = simulate_install_size(job.packages);
    } else {
      result.extras = simulate_autoremove_extras(job.packages);
    }

    {
      std::lock_guard<std::mutex> lock(mu_);
      if (stop_) {
        return;
      }
      results_.push_back(std::move(result));
      notify = notify_;
      alive = alive_;
    }
    if (notify && alive && alive->load()) {
      notify();
    }
  }
}

}  // namespace sc
}  // namespace lcos
