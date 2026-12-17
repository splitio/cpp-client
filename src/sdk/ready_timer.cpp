#include "sdk/ready_timer.hpp"

#include <utility>

#include "runtime/thread_start.hpp"

namespace split::detail {

ReadyTimer::ReadyTimer(Expired on_expired) : on_expired_(std::move(on_expired)) {
    thread_ = runtime::StartThread([this] { Run(); });
}

ReadyTimer::~ReadyTimer() { Stop(); }

void ReadyTimer::Arm(const std::string& scope, std::chrono::steady_clock::time_point deadline) {
    {
        std::lock_guard<std::mutex> lock(mutex_);
        if (stopped_) return;
        deadlines_[scope] = deadline;
    }
    wake_.notify_one();
}

void ReadyTimer::Cancel(const std::string& scope) {
    std::lock_guard<std::mutex> lock(mutex_);
    deadlines_.erase(scope);
}

void ReadyTimer::Stop() {
    {
        std::lock_guard<std::mutex> lock(mutex_);
        stopped_ = true;
        deadlines_.clear();
    }
    wake_.notify_all();
    if (thread_.joinable() && std::this_thread::get_id() != thread_.get_id()) thread_.join();
}

std::vector<std::string> ReadyTimer::TakeDue(std::chrono::steady_clock::time_point& next) {
    std::vector<std::string> due;
    const auto now = std::chrono::steady_clock::now();
    next = std::chrono::steady_clock::time_point::max();
    for (auto it = deadlines_.begin(); it != deadlines_.end();) {
        if (it->second <= now) {
            due.push_back(it->first);
            it = deadlines_.erase(it);
        } else {
            if (it->second < next) next = it->second;
            ++it;
        }
    }
    return due;
}

void ReadyTimer::Run() {
    std::unique_lock<std::mutex> lock(mutex_);
    while (!stopped_) {
        auto next = std::chrono::steady_clock::time_point::max();
        const auto due = TakeDue(next);
        if (!due.empty()) {
            lock.unlock();
            for (const auto& scope : due) on_expired_(scope);
            lock.lock();
            continue;
        }
        if (next == std::chrono::steady_clock::time_point::max()) {
            wake_.wait(lock);
        } else {
            wake_.wait_until(lock, next);
        }
    }
}

}  // namespace split::detail
