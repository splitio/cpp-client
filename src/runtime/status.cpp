#include "runtime/status.hpp"
#include <algorithm>

#include "runtime/config.hpp"

namespace split::runtime {

void Health::RecordSuccess(Resource resource) {
    std::lock_guard<std::mutex> lock(mutex_);
    state_.last_successful_sync[resource] = NowMs();
}

void Health::SetMode(SyncMode mode) {
    std::lock_guard<std::mutex> lock(mutex_);
    state_.mode = mode;
}

void Health::SetReady() {
    {
        std::lock_guard<std::mutex> lock(mutex_);
        state_.ready = true;
    }
    ready_changed_.notify_all();
}

bool Health::IsReady() const {
    std::lock_guard<std::mutex> lock(mutex_);
    return state_.ready;
}

bool Health::WaitReady(std::chrono::milliseconds timeout) const {
    std::unique_lock<std::mutex> lock(mutex_);
    ready_changed_.wait_for(lock, timeout, [&] { return state_.ready || closed_; });
    return state_.ready;
}

void Health::Close() {
    {
        std::lock_guard<std::mutex> lock(mutex_);
        closed_ = true;
    }
    ready_changed_.notify_all();
}

Status Health::status() const {
    std::lock_guard<std::mutex> lock(mutex_);
    return state_;
}

std::shared_ptr<StopSignal> StopSignal::Child() {
    auto out = std::make_shared<StopSignal>();
    std::lock_guard<std::mutex> lock(mutex_);
    if (stopped_) {
        out->stopped_ = true;
        return out;
    }
    children_.erase(std::remove_if(children_.begin(), children_.end(), [](const auto& w) { return w.expired(); }),
                    children_.end());
    children_.push_back(out);
    return out;
}

void StopSignal::RequestStop() {
    std::vector<std::weak_ptr<StopSignal>> children;
    {
        std::lock_guard<std::mutex> lock(mutex_);
        stopped_ = true;
        children.swap(children_);
    }
    changed_.notify_all();
    for (const auto& w : children) {
        if (auto c = w.lock()) c->RequestStop();
    }
}

bool StopSignal::StopRequested() const {
    std::lock_guard<std::mutex> lock(mutex_);
    return stopped_;
}

bool StopSignal::WaitFor(std::chrono::milliseconds duration) const {
    std::unique_lock<std::mutex> lock(mutex_);
    return changed_.wait_for(lock, duration, [&] { return stopped_; });
}

}  // namespace split::runtime
