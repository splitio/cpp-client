#ifndef SPLIT_RUNTIME_PUSH_HPP_
#define SPLIT_RUNTIME_PUSH_HPP_

#include <functional>
#include <memory>

#include "runtime/config.hpp"
#include "runtime/http.hpp"
#include "runtime/status.hpp"
#include "runtime/sync.hpp"
#include "runtime/telemetry.hpp"

namespace split::runtime {

// Streaming synchronization, ported from `push.rs` (Python `push/manager.py`,
// `push/splitsse.py`, `push/sse.py`, `push/processor.py`, `push/workers.py` and the push status
// handler in `sync/manager.py`). Parsing and the status state machine are in `core/push`.
//
// Threads: the caller's thread runs the status handler; one thread per streaming connection
// (auth, then the event stream); one feature flag worker and one segment worker; and a polling
// thread while streaming is down. Polling takes over while streaming is down and for good after
// a non-retryable error.

using PushTelemetrySink = std::function<void(const PushTelemetry&)>;

// Runs after the initial sync until `stop` fires.
void RunStreaming(const std::shared_ptr<SyncContext>& sync, const RuntimeConfig& config, const HttpClient& auth_http,
                  const HttpClient& stream_http, PushTelemetrySink telemetry, const std::shared_ptr<StopSignal>& stop);

// Last four characters of the SDK key, sent as SplitSDKClientKey.
std::string ClientKey(const std::string& sdk_key);

}  // namespace split::runtime

#endif
