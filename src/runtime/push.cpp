#include "runtime/push.hpp"

#include <algorithm>
#include <array>
#include <atomic>
#include <chrono>
#include <condition_variable>
#include <deque>
#include <functional>
#include <map>
#include <memory>
#include <mutex>
#include <optional>
#include <string>
#include <system_error>
#include <thread>
#include <tuple>
#include <utility>
#include <variant>
#include <vector>

#include "core/push.hpp"
#include "runtime/api.hpp"
#include "runtime/flavor.hpp"
#include "runtime/thread_start.hpp"

namespace split::runtime {

namespace {

using Clock = std::chrono::steady_clock;

// Longest SSE line kept while waiting for its terminator.
constexpr std::size_t kMaxLineBytes = 32 * 1024 * 1024;

// Bounded queues retain the newest work. Losing work forces a polling resync.
template <typename T>
class Channel {
public:
    bool Send(T item, std::size_t payload_bytes = 0) {
        const std::size_t bytes = sizeof(T) + payload_bytes;
        bool complete = true;
        {
            std::lock_guard<std::mutex> lock(mutex_);
            if (closed_ || bytes > core::kMaxSseEventBytes) return false;
            while (!items_.empty() && (items_.size() >= 1024 || bytes > core::kMaxSseEventBytes - queued_bytes_)) {
                queued_bytes_ -= items_.front().second;
                items_.pop_front();
                complete = false;
            }
            items_.emplace_back(std::move(item), bytes);
            queued_bytes_ += bytes;
        }
        changed_.notify_one();
        return complete;
    }

    // nullopt once closed. With a timeout, also nullopt when it elapses.
    std::optional<T> Recv(std::optional<std::chrono::milliseconds> timeout = std::nullopt) {
        std::unique_lock<std::mutex> lock(mutex_);
        const auto ready = [&] { return closed_ || !items_.empty(); };
        if (timeout) {
            if (!changed_.wait_for(lock, *timeout, ready)) return std::nullopt;
        } else {
            changed_.wait(lock, ready);
        }
        if (closed_) return std::nullopt;
        T item = std::move(items_.front().first);
        queued_bytes_ -= items_.front().second;
        items_.pop_front();
        return item;
    }

    void Close() {
        {
            std::lock_guard<std::mutex> lock(mutex_);
            closed_ = true;
            items_.clear();
            queued_bytes_ = 0;
        }
        changed_.notify_all();
    }

private:
    std::mutex mutex_;
    std::condition_variable changed_;
    std::deque<std::pair<T, std::size_t>> items_;
    std::size_t queued_bytes_ = 0;
    bool closed_ = false;
};

struct FlagWork {
    // Set for an update; unset for a kill.
    std::optional<core::DefinitionUpdate> update;
    UpdateFromSse kind = UpdateFromSse::kSplit;
    std::int64_t change_number = 0;
};

struct SegmentWork {
    std::string name;
    std::optional<std::int64_t> change_number;
};

// Client-side: a change to the memberships of one served key.
struct MembershipWork {
    std::string key;
    bool large = false;
    std::int64_t change_number = 0;
    // KeyList or SegmentRemoval: apply these names instead of fetching.
    bool delta = false;
    std::vector<std::string> added;
    std::vector<std::string> removed;
    // Spreads the fetch of many devices over time (the notification's interval and seed).
    Millis delay{0};
};

enum class End { kRefresh, kClosed };

struct Context {
    std::shared_ptr<SyncContext> sync;
    AuthApi auth;
    HttpClient stream;
    std::string stream_base;
    Headers stream_headers;
    Channel<std::pair<std::uint64_t, core::PushStatus>> status;
    Channel<FlagWork> flags;
    Channel<SegmentWork> segments;
    std::atomic<bool> workers_enabled{false};
    PushTelemetrySink telemetry;
    std::shared_ptr<StopSignal> stop;
    Logger logger;
    // Client-side SDKs only: the key's membership updates have somewhere to go.
    Channel<MembershipWork> memberships;
    std::shared_ptr<const Flavor> flavor;

    // The membership feeds of the served keys; empty for server-side SDKs, which have none.
    std::vector<std::shared_ptr<MembershipFeed>> Feeds() const { return sync->segment_feed().membership_feeds(); }
    // The feed of one key, or null when it is no longer served.
    std::shared_ptr<MembershipFeed> FeedFor(const std::string& key) const {
        for (auto& feed : Feeds()) {
            if (feed->key() == key) return std::move(feed);
        }
        return nullptr;
    }

    void Record(const PushTelemetry& event) const {
        if (telemetry) telemetry(event);
    }
    void Record(PushTelemetry::Kind kind) const {
        PushTelemetry t;
        t.kind = kind;
        Record(t);
    }
    void RecordEvent(StreamingEventType type, std::int64_t data) const {
        PushTelemetry t;
        t.kind = PushTelemetry::Kind::kStreaming;
        t.type = type;
        t.data = data;
        t.timestamp = NowMs();
        Record(t);
    }
    void Feedback(std::uint64_t generation, std::optional<core::PushStatus> s) {
        if (s) status.Send({generation, *s});
    }
};

// Runs `fn` on behalf of a background thread. An exception must not leave the thread: it would end the
// host process. It is logged at ERROR with its text (HTTP errors reach here with the SDK key and query already
// scrubbed) and false is returned.
template <typename F>
bool Guarded(const Logger& logger, const char* what, F&& fn) {
    try {
        fn();
        return true;
    } catch (const std::exception& e) {
        logger.Error(std::string("Unexpected exception in ") + what + " (" + e.what() + ")");
    } catch (...) {
        logger.Error(std::string("Unexpected exception in ") + what + " (unknown exception)");
    }
    return false;
}

// STREAMING_STATUS telemetry for a status change caused by occupancy or control.
void RecordStatus(const Context& ctx, std::optional<core::PushStatus> s) {
    if (!s) return;
    switch (*s) {
        case core::PushStatus::kUp:
            ctx.RecordEvent(StreamingEventType::kStreamingStatus, event_data::kStreamingEnabled);
            break;
        case core::PushStatus::kDown:
            ctx.RecordEvent(StreamingEventType::kStreamingStatus, event_data::kStreamingPaused);
            break;
        case core::PushStatus::kNonRetryableError:
            ctx.RecordEvent(StreamingEventType::kStreamingStatus, event_data::kStreamingDisabled);
            break;
        case core::PushStatus::kRetryableError: break;
    }
}

bool EndsWith(const std::string& s, const char* suffix) {
    const std::string_view x(suffix);
    return s.size() >= x.size() && s.compare(s.size() - x.size(), x.size(), x) == 0;
}

}  // namespace

std::string ClientKey(const std::string& sdk_key) {
    std::size_t pos = sdk_key.size();
    for (int chars = 0; chars < 4 && pos > 0; ++chars) {
        --pos;
        while (pos > 0 && (static_cast<unsigned char>(sdk_key[pos]) & 0xC0) == 0x80) --pos;
    }
    return sdk_key.substr(pos);
}

namespace {

// What a membership notification asks of the worker.
enum class MembershipPlan {
    kIgnore,  // The notification does not concern this key.
    kDelta,   // Apply the names in the work item.
    kFetch,   // Fetch the memberships.
};

// Decides what to do with a notification, filling `work` for a delta. A notification that cannot
// be used as an instant update falls back to a fetch, like in JS `handleMySegmentsUpdate`. Throws
// core::ParseError for a payload that cannot be decoded.
MembershipPlan PlanMembership(const Context& ctx, const core::MembershipUpdate& m, std::uint64_t key_hash,
                              MembershipWork& work) {
    std::optional<core::Compression> compression = core::Compression::kNone;
    if (m.compression) compression = core::CompressionFromCode(*m.compression);
    switch (m.kind()) {
        case core::MembershipStrategy::kBoundedFetch:
            if (m.data && compression) {
                const std::string bitmap = core::DecodeBitmap(*m.data, *compression);
                return core::BitmapContains(bitmap, key_hash) ? MembershipPlan::kFetch : MembershipPlan::kIgnore;
            }
            ctx.logger.Warning("Could not parse the BoundedFetchRequest membership update; fetching");
            return MembershipPlan::kFetch;
        case core::MembershipStrategy::kKeyList:
            if (m.data && compression && !m.names.empty()) {
                const core::KeyList list = core::DecodeKeyList(*m.data, *compression);
                if (list.added.count(key_hash) > 0) {
                    work.added = {m.names.front()};
                } else if (list.removed.count(key_hash) > 0) {
                    work.removed = {m.names.front()};
                } else {
                    return MembershipPlan::kIgnore;
                }
                return MembershipPlan::kDelta;
            }
            ctx.logger.Warning("Could not parse the KeyList membership update; fetching");
            return MembershipPlan::kFetch;
        case core::MembershipStrategy::kSegmentRemoval:
            if (!m.names.empty()) {
                work.removed = m.names;
                return MembershipPlan::kDelta;
            }
            ctx.logger.Warning("The SegmentRemoval membership update names no segment; fetching");
            return MembershipPlan::kFetch;
        case core::MembershipStrategy::kUnboundedFetch: break;
    }
    return MembershipPlan::kFetch;
}

// Queues the notification for the membership worker if it concerns `feed`'s key. False when the queue is
// full.
bool QueueMembership(Context& ctx, const MembershipFeed& feed, const core::MembershipUpdate& m) {
    MembershipWork work;
    work.key = feed.key();
    work.large = m.large;
    work.change_number = m.change_number;
    MembershipPlan plan = MembershipPlan::kFetch;
    try {
        plan = PlanMembership(ctx, m, core::MembershipKeyHash(feed.key()), work);
    } catch (const core::ParseError& e) {
        ctx.logger.Warning(std::string("Could not parse a membership update; fetching: ") + e.what());
        work.added.clear();
        work.removed.clear();
    }
    switch (plan) {
        case MembershipPlan::kIgnore: return true;
        case MembershipPlan::kDelta:
            work.delta = true;
            return ctx.memberships.Send(work, work.added.size() + work.removed.size());
        case MembershipPlan::kFetch: break;
    }
    work.delta = false;
    work.delay = std::chrono::duration_cast<Millis>(core::MembershipDelay(m, feed.key()));
    return ctx.memberships.Send(work);
}

// Client-side membership notification: each served key decides whether it concerns it.
bool HandleMembership(Context& ctx, const core::MembershipUpdate& m) {
    bool queued = true;
    for (const auto& feed : ctx.Feeds()) queued = QueueMembership(ctx, *feed, m) && queued;
    return queued;
}

// True for a CONTROL notification of type STREAMING_RESET. The core parser knows only the control types
// that change the streaming status, so this one is recognised here before the data goes there.
bool IsStreamingReset(const std::string& kind, const std::string& data) {
    constexpr const char* kReset = "STREAMING_RESET";
    if (kind != core::kSseEventMessage || data.find(kReset) == std::string::npos) return false;
    try {
        const core::Json outer = core::Json::parse(data);
        if (!outer.is_object() || !outer.contains("data") || !outer.at("data").is_string()) return false;
        const core::Json inner = core::Json::parse(outer.at("data").get_ref<const std::string&>());
        const auto field = [&](const char* name) {
            return inner.is_object() && inner.contains(name) && inner.at(name).is_string()
                       ? inner.at(name).get<std::string>()
                       : std::string();
        };
        return field("type") == "CONTROL" && field("controlType") == kReset;
    } catch (const core::Json::exception&) {
        return false;
    }
}

// Handles a STREAMING_RESET (Dart `ControlReset`): close the connection and authenticate again for a fresh
// token (the served keys are read again too). Polling covers the gap, as for any other connection error.
// False when the event is something else.
bool HandleStreamingReset(Context& ctx, std::uint64_t generation, const core::SseEvent& event,
                          core::PushStatusTracker& tracker) {
    if (!event.data || !IsStreamingReset(event.event.value_or(core::kSseEventMessage), *event.data)) return false;
    ctx.logger.Info("streaming reset requested by the server. re-authenticating and reconnecting.");
    tracker.NotifySseShutdownExpected();
    ctx.Feedback(generation, core::PushStatus::kRetryableError);
    return true;
}

// Approximate size of a definition update in the worker queue.
std::size_t UpdateBytes(const core::DefinitionUpdate& update) {
    return update.channel.size() + (update.definition ? update.definition->size() : 0);
}

void HandleControl(Context& ctx, std::uint64_t generation, const core::Control& c, core::PushStatusTracker& tracker) {
    const auto st = tracker.HandleControl(c.control_type, c.timestamp.value_or(0));
    if (st)
        ctx.logger.Info(std::string("Streaming control message from the server: ") +
                        core::ControlTypeName(c.control_type));
    RecordStatus(ctx, st);
    ctx.Feedback(generation, st);
}

void HandleAblyError(Context& ctx, std::uint64_t generation, const core::AblyError& e,
                     core::PushStatusTracker& tracker) {
    ctx.RecordEvent(StreamingEventType::kAblyError, e.code.value_or(0));
    if (!e.ShouldBeIgnored()) {
        // The code and the help link identify the error; the message is left out, as it can quote the token.
        ctx.logger.Warning("Streaming error from the server (code " +
                           (e.code ? std::to_string(*e.code) : std::string("none")) + ", HTTP status " +
                           (e.status_code ? std::to_string(*e.status_code) : std::string("none")) +
                           (e.href ? ", see " + *e.href : std::string()) + "); " +
                           (e.IsRetryable() ? "the token expired, so the SDK reconnects with a new one"
                                            : "streaming stops and the SDK keeps polling"));
    }
    ctx.Feedback(generation, tracker.HandleAblyError(e));
}

// Routes one SSE event (PushManager._event_handler and MessageProcessor.handle).
bool HandleEvent(Context& ctx, std::uint64_t generation, const core::SseEvent& event,
                 core::PushStatusTracker& tracker) {
    if (!event.data) return true;
    const std::string kind = event.event.value_or(core::kSseEventMessage);
    std::optional<core::Notification> notification;
    try {
        notification = core::ParseIncomingEvent(kind, *event.data);
    } catch (const core::ParseError& e) {
        ctx.logger.Error("Could not parse a streaming event of type " + kind + " (" + e.what() + "); it is ignored.");
        return true;
    }
    if (!notification) return true;
    if (auto* u = std::get_if<core::SplitUpdate>(&*notification)) {
        return ctx.flags.Send(FlagWork{u->update, UpdateFromSse::kSplit, u->update.change_number},
                              UpdateBytes(u->update));
    } else if (auto* r = std::get_if<core::RuleBasedSegmentUpdate>(&*notification)) {
        return ctx.flags.Send(FlagWork{r->update, UpdateFromSse::kRuleBasedSegment, r->update.change_number},
                              UpdateBytes(r->update));
    } else if (auto* k = std::get_if<core::SplitKill>(&*notification)) {
        ctx.sync->KillLocally(k->split_name, k->default_treatment, k->change_number);
        return ctx.flags.Send(FlagWork{std::nullopt, UpdateFromSse::kSplit, k->change_number});
    } else if (auto* s = std::get_if<core::SegmentUpdate>(&*notification)) {
        return ctx.segments.Send(SegmentWork{s->segment_name, s->change_number}, s->segment_name.size());
    } else if (auto* m = std::get_if<core::MembershipUpdate>(&*notification)) {
        return HandleMembership(ctx, *m);
    } else if (auto* o = std::get_if<core::Occupancy>(&*notification)) {
        ctx.RecordEvent(
            EndsWith(o->channel, "pri") ? StreamingEventType::kOccupancyPri : StreamingEventType::kOccupancySec,
            o->publishers);
        const auto st = tracker.HandleOccupancy(o->channel, o->timestamp.value_or(0), o->publishers);
        RecordStatus(ctx, st);
        ctx.Feedback(generation, st);
    } else if (auto* c = std::get_if<core::Control>(&*notification)) {
        HandleControl(ctx, generation, *c, tracker);
    } else if (auto* e = std::get_if<core::AblyError>(&*notification)) {
        HandleAblyError(ctx, generation, *e, tracker);
    }
    return true;
}

// The state of one SSE connection: turns the bytes of the response into events, marks the
// connection as up on the first one, and decides when the token is due for a refresh.
class SseSession {
public:
    // `keys_version` is the version of the served keys when the token was asked for: the connection
    // ends for a new token as soon as the keys change.
    SseSession(Context& ctx, std::uint64_t generation, const core::Token& token, core::PushStatusTracker& tracker,
               const std::atomic<bool>& cancel, std::uint64_t keys_version)
        : ctx_(ctx),
          generation_(generation),
          token_(token),
          tracker_(tracker),
          cancel_(cancel),
          keys_version_(keys_version) {
        const auto& timings = ctx.sync->timings();
        // Refresh even unusually long-lived tokens daily; keep chrono arithmetic bounded.
        const Millis lifetime(std::min<std::int64_t>(token.RefreshInSecs(0), 86'400) * 1000);
        // Short-lived tokens refresh halfway through their lifetime instead of looping immediately, but
        // never sooner than the floor: a token that is already (nearly) expired must not spin.
        const Millis due =
            lifetime > timings.token_refresh_grace ? lifetime - timings.token_refresh_grace : lifetime / 2;
        refresh_after_ = std::max(due, timings.token_refresh_min);
    }

    // Takes a chunk of the response. False ends the connection.
    bool OnChunk(std::string_view chunk) {
        buffer_.append(chunk);
        std::size_t start = 0;
        for (std::size_t pos; (pos = buffer_.find('\n', start)) != std::string::npos; start = pos + 1) {
            if (!OnLine(std::string_view(buffer_).substr(start, pos - start))) return false;
        }
        buffer_.erase(0, start);
        if (buffer_.size() > kMaxLineBytes) {
            ctx_.logger.Error("Streaming line longer than " + std::to_string(kMaxLineBytes) + " bytes; reconnecting");
            return false;
        }
        return !Cancelled();
    }

    // Polled while connected. True ends the connection: cancelled, or the token is due for refresh.
    bool ShouldStop() {
        if (Cancelled()) return true;
        // The proactive refresh waits while streaming is paused (no publishers, or STREAMING_PAUSED): the
        // new connection would be paused too. The token is refreshed once streaming resumes.
        if (refresh_at_ && Clock::now() >= *refresh_at_ && tracker_.last_status() != core::PushStatus::kDown) {
            refresh_hit_ = true;
        }
        if (ctx_.sync->segment_feed().keys_version() != keys_version_) refresh_hit_ = true;
        return refresh_hit_;
    }

    bool RefreshDue() const noexcept { return refresh_hit_; }

private:
    bool Cancelled() const { return cancel_.load() || ctx_.stop->StopRequested(); }

    bool OnLine(std::string_view line) {
        std::optional<core::SseEvent> event;
        try {
            event = decoder_.PushLine(line);
        } catch (const core::ParseError&) {
            ctx_.logger.Warning("Invalid or oversized streaming event; reconnecting");
            return false;
        }
        if (!event) return true;
        if (!connected_) OnFirstEvent(*event);
        if (HandleStreamingReset(ctx_, generation_, *event, tracker_)) return true;
        if (!HandleEvent(ctx_, generation_, *event, tracker_)) {
            ctx_.logger.Warning("Streaming work queue full; reconnecting with a polling resync");
            return false;
        }
        return true;
    }

    void OnFirstEvent(const core::SseEvent& event) {
        connected_ = true;
        if (event.event == std::optional<std::string>(core::kSseEventError)) return;
        ctx_.logger.Info("sse initial event received. enabling");
        // A tracker carried over a token refresh may still be paused: stay in polling until it resumes.
        if (tracker_.last_status() == core::PushStatus::kUp) ctx_.Feedback(generation_, core::PushStatus::kUp);
        ctx_.RecordEvent(StreamingEventType::kConnectionEstablished, 0);
        ctx_.RecordEvent(StreamingEventType::kTokenRefresh, token_.exp * 1000);
        refresh_at_ = Clock::now() + refresh_after_;
    }

    Context& ctx_;
    const std::uint64_t generation_;
    const core::Token& token_;
    core::PushStatusTracker& tracker_;
    const std::atomic<bool>& cancel_;
    const std::uint64_t keys_version_;
    Millis refresh_after_{0};
    std::optional<Clock::time_point> refresh_at_;
    bool refresh_hit_ = false;
    bool connected_ = false;
    core::SseDecoder decoder_;
    std::string buffer_;
};

// One SSE connection (SplitSSEClient and SSEClient): no bytes for the idle timeout closes it.
End ReadStream(Context& ctx, std::uint64_t generation, const core::Token& token, core::PushStatusTracker& tracker,
               const std::atomic<bool>& cancel, std::uint64_t keys_version) {
    Query query{{"v", "1.1"}, {"accessToken", token.token}, {"channels", token.ChannelsParam()}};
    ctx.flavor->AddStreamQuery(query, ctx.stream_headers);
    SseSession session(ctx, generation, token, tracker, cancel, keys_version);
    const StreamSink sink = [&](std::string_view chunk) {
        try {
            return session.OnChunk(chunk);
        } catch (const std::exception& e) {
            ctx.logger.Error(std::string("Processing a streaming event failed (") + e.what() + "); reconnecting");
        } catch (...) {
            ctx.logger.Error("Processing a streaming event failed (unknown exception); reconnecting");
        }
        return false;
    };
    const std::function<bool()> stop = [&] { return session.ShouldStop(); };
    StreamEnd end;
    try {
        end = ctx.stream.Stream(ctx.stream_base, ctx.flavor->StreamPath(), query, ctx.stream_headers,
                                ctx.sync->timings().sse_idle_timeout, sink, stop);
    } catch (const HttpError& e) {
        ctx.logger.Warning(std::string("Streaming connection failed (") + e.what() +
                           "); polling covers the gap until it reconnects.");
        return End::kClosed;
    }
    if (end.reason == StreamEnd::Reason::kStopped && (end.status < 200 || end.status >= 300)) {
        // Stopped by this SDK before the server answered: a Destroy(), or a key added and a new token due.
        // Not a rejection, so nothing to report and no backoff.
        return session.RefreshDue() ? End::kRefresh : End::kClosed;
    }
    if (end.status < 200 || end.status >= 300) {
        ctx.logger.Error("Streaming connection rejected with HTTP status " + std::to_string(end.status) +
                         "; polling covers the gap until it reconnects.");
        return End::kClosed;
    }
    if (session.RefreshDue()) return End::kRefresh;
    if (end.reason == StreamEnd::Reason::kIdle) {
        ctx.logger.Info("Streaming connection idle (no data or keepalive); reconnecting.");
    } else if (end.reason == StreamEnd::Reason::kClosed) {
        // kCaller is logged where the SDK chose to end it; kStopped is this SDK stopping.
        ctx.logger.Warning("Streaming connection closed by the server or the network" +
                           (end.message.empty() ? std::string() : " (" + end.message + ")") + "; reconnecting.");
    }
    return End::kClosed;
}

// Keeps token refreshes from spinning against the auth endpoint. A refresh that comes sooner than the
// floor after its connection started (a changed set of served keys) is let through once, then waits
// with a growing backoff for as long as the refreshes keep coming back that quickly.
class RefreshPacer {
public:
    explicit RefreshPacer(const SyncTimings& timings)
        : min_(timings.token_refresh_min), backoff_(timings.push_backoff_base, timings.push_backoff_max) {}

    void Connected() { connected_at_ = Clock::now(); }

    // How long to wait before authenticating again, after the connection ended for a refresh.
    Millis NextWait() {
        if (Clock::now() - connected_at_ >= min_) {
            quick_ = 0;
            backoff_.Reset();
            return Millis(0);
        }
        return quick_++ > 0 ? backoff_.NextWait() : Millis(0);
    }

private:
    Millis min_;
    Backoff backoff_;
    Clock::time_point connected_at_ = Clock::now();
    unsigned quick_ = 0;
};

// Waits up to `wait`, in short slices so that a cancelled connection ends promptly. False when
// cancelled or stopped before the wait was over.
bool WaitUnlessCancelled(Context& ctx, Millis wait, const std::function<bool()>& cancelled) {
    const auto until = Clock::now() + wait;
    while (!cancelled()) {
        const auto left = std::chrono::duration_cast<Millis>(until - Clock::now());
        if (left.count() <= 0) return true;
        if (ctx.stop->WaitFor(std::min(left, Millis(100)))) return false;
    }
    return false;
}

// A failed streaming authentication: reports it and tells the supervisor whether to try again. A request that
// Destroy() aborted in flight is not an error to report.
void OnAuthFailure(Context& ctx, std::uint64_t generation, const ApiError& e, const std::function<bool()>& cancelled) {
    if (cancelled()) return;
    const bool client_error = e.status() && *e.status() >= 400 && *e.status() < 500;
    if (client_error) ctx.Record(PushTelemetry::Kind::kAuthRejection);
    // A 4xx other than 408 (timeout) and 429 (rate limit) means the request itself is refused, typically a wrong
    // SDK key: retrying the same request cannot succeed. Streaming stays off and polling goes on (like pushEnabled
    // false); the error is logged once, because no retry follows.
    if (client_error && *e.status() != 408 && *e.status() != 429) {
        ctx.logger.Error("Streaming authentication was rejected with HTTP status " + std::to_string(*e.status()) +
                         "; streaming is disabled and the SDK continues with polling. Check the SDK key.");
        ctx.Feedback(generation, core::PushStatus::kNonRetryableError);
        return;
    }
    ctx.logger.Warning(std::string("Streaming authentication failed (") + e.what() +
                       "); retrying with backoff, polling meanwhile.");
    if (!cancelled()) ctx.Feedback(generation, core::PushStatus::kRetryableError);
}

// One round of the connection flow: authenticate, connect, read events. True when the token is to be
// refreshed and the flow goes on; false when the connection thread is done.
bool ConnectOnce(const std::shared_ptr<Context>& ctx, std::uint64_t generation, const std::atomic<bool>& cancel,
                 core::PushStatusTracker& tracker, RefreshPacer& pacer) {
    const std::function<bool()> cancelled = [&] { return cancel.load() || ctx->stop->StopRequested(); };
    core::Token token;
    // Read first: a key added while the token is being fetched is not in it.
    const std::uint64_t keys_version = ctx->sync->segment_feed().keys_version();
    try {
        token = ctx->auth.Authenticate();
    } catch (const ApiError& e) {
        OnAuthFailure(*ctx, generation, e, cancelled);
        return false;
    }
    if (!token.push_enabled) {
        ctx->logger.Info(
            "Streaming is disabled for this SDK key by the server (pushEnabled false); the SDK uses polling.");
        ctx->Feedback(generation, core::PushStatus::kNonRetryableError);
        return false;
    }
    ctx->Record(PushTelemetry::Kind::kTokenRefresh);
    ctx->logger.Debug("auth token fetched. connecting to streaming.");
    pacer.Connected();
    const End end = ReadStream(*ctx, generation, token, tracker, cancel, keys_version);
    if (cancelled()) return false;
    if (end == End::kRefresh) {
        ctx->logger.Info("retriggering authentication flow.");
        ctx->RecordEvent(StreamingEventType::kSseConnectionError, event_data::kConnectionRequested);
        return WaitUnlessCancelled(*ctx, pacer.NextWait(), cancelled);
    }
    const auto status = tracker.HandleDisconnect();
    ctx->RecordEvent(StreamingEventType::kSseConnectionError,
                     status ? event_data::kConnectionNonRequested : event_data::kConnectionRequested);
    ctx->Feedback(generation, status);
    return false;
}

// Connection flow (PushManager._trigger_connection_flow): authenticate, connect, read events,
// and authenticate again when the token is about to expire. An unexpected exception ends the
// connection like any other error: the supervisor polls, backs off and connects again.
void HandleConnection(const std::shared_ptr<Context>& ctx, std::uint64_t generation,
                      const std::shared_ptr<std::atomic<bool>>& cancel) {
    const auto cancelled = [&] { return cancel->load() || ctx->stop->StopRequested(); };
    RefreshPacer pacer(ctx->sync->timings());
    // Kept across token refreshes: the paused and occupancy state belongs to the stream, not to a token.
    core::PushStatusTracker tracker;
    while (!cancelled()) {
        bool again = false;
        const bool ok = Guarded(ctx->logger, "the streaming connection",
                                [&] { again = ConnectOnce(ctx, generation, *cancel, tracker, pacer); });
        if (!ok && !cancelled()) ctx->Feedback(generation, core::PushStatus::kRetryableError);
        if (!ok || !again) return;
    }
}

}  // namespace

namespace {

NameSet RuleBasedSegmentNames(const core::Flag& flag) {
    NameSet out;
    for (const auto& c : flag.conditions) {
        for (const auto& m : c.matchers) {
            if (const auto* r = std::get_if<core::kind::InRuleBasedSegment>(&m.kind)) out.insert(r->segment);
        }
    }
    return out;
}

// What an instant update changed. The follow-up work runs after the flag lock is released.
struct AppliedUpdate {
    NameSet segments;    // Segments the stored flag or rule-based segment references.
    NameSet rule_based;  // Rule-based segments the stored flag references.
    NameSet changed_flags;
    bool changed_rbs = false;
};

// Mirrors a stored instant update into the device cache, as a fetch does, so a restart does not read an older
// definition under a newer change number. Runs under the flag fetch lock; the cache is saved after it is released.
void RecordInstantUpdate(SyncContext& sync, const core::Json& definition, const core::DefinitionUpdate& update,
                         UpdateFromSse kind) {
    const auto& cache = sync.cache();
    if (!cache) return;
    SplitChanges changes;
    Changes& page = kind == UpdateFromSse::kSplit ? changes.ff : changes.rbs;
    page.d.push_back(definition);
    page.s = update.previous_change_number.value_or(-1);
    page.t = update.change_number;
    cache->RecordFlags(changes, false);
}

// Stores an instant update when it is the next one. False when a fetch is needed instead. Throws
// core::ParseError or std::runtime_error for a payload that cannot be applied. Runs under the flag
// fetch lock, so a fetch or proxy spec reset cannot interleave with the check and the write.
bool StoreInstantUpdate(SyncContext& sync, const core::DefinitionUpdate& update, UpdateFromSse kind,
                        AppliedUpdate& applied) {
    const auto current = sync.storage().snapshot();
    if (!update.IsInstantUpdate(kind == UpdateFromSse::kSplit ? current->flag_change_number()
                                                              : current->RuleBasedSegmentChangeNumber())) {
        return false;
    }
    const auto definition = update.DecodeDefinition();
    if (!definition) throw std::runtime_error("missing definition");
    const std::int64_t cn = update.change_number;
    if (kind == UpdateFromSse::kSplit) {
        auto flag = sync.ParseFlag(*definition, "the streamed update is not applied");
        if (!flag) throw std::runtime_error("invalid feature flag definition");
        applied.rule_based = RuleBasedSegmentNames(*flag);
        std::vector<core::Flag> flags;
        flags.push_back(std::move(*flag));
        std::tie(applied.segments, applied.changed_flags) = sync.storage().UpdateFlags(std::move(flags), cn, false);
        RecordInstantUpdate(sync, *definition, update, kind);
    } else {
        auto rbs = sync.ParseRbs(*definition, "the streamed update is not applied");
        if (!rbs) throw std::runtime_error("invalid rule-based segment definition");
        std::vector<core::RuleBasedSegment> list;
        list.push_back(std::move(*rbs));
        std::tie(applied.segments, applied.changed_rbs) =
            sync.storage().UpdateRuleBasedSegments(std::move(list), cn, false);
        RecordInstantUpdate(sync, *definition, update, kind);
    }
    return true;
}

// Fetches the referenced segments that are not stored yet.
void FetchNewSegments(Context& ctx, const NameSet& segments) {
    SyncContext& sync = *ctx.sync;
    for (const auto& name : segments) {
        if (sync.storage().snapshot()->SegmentChangeNumber(name)) continue;
        ctx.logger.Debug("Fetching new segment " + name);
        try {
            sync.segment_feed().SynchronizeOne(name, std::nullopt);
        } catch (const std::exception& e) {
            ctx.logger.Debug("segment " + name + " fetch failed: " + e.what());
        }
    }
}

// Rule-based segments have their own change numbers; the flag's is not a target for them, so any
// that are missing are fetched with a full flag synchronization.
void FetchMissingRuleBasedSegments(Context& ctx, const NameSet& rule_based) {
    const auto snap = ctx.sync->storage().snapshot();
    const bool missing = std::any_of(rule_based.begin(), rule_based.end(), [&](const std::string& name) {
        return snap->rule_based_segment(name) == nullptr;
    });
    if (!missing) return;
    ctx.logger.Debug("Fetching new rule based segment(s)");
    try {
        ctx.sync->SynchronizeSplits(std::nullopt, std::nullopt, true, FetchTrigger::kStreaming);
    } catch (const SyncError& e) {
        // The layers below log at DEBUG; this is the one report of the failure (none when Destroy() cut it short).
        if (ctx.stop->StopRequested()) return;
        ctx.logger.Error(e.kind() == SyncError::Kind::kUriTooLong ? "URI too long exception caught, sync failed"
                                                                  : "feature flags sync failed");
    }
}

// Instant update (_apply_iff_if_needed). False when a fetch is needed instead. Throws
// core::ParseError or std::runtime_error for a payload that cannot be applied.
bool ApplyInstantUpdate(Context& ctx, const core::DefinitionUpdate& update, UpdateFromSse kind) {
    SyncContext& sync = *ctx.sync;
    AppliedUpdate applied;
    if (!sync.WithFlagLock([&] { return StoreInstantUpdate(sync, update, kind, applied); })) return false;
    if (sync.cache()) sync.cache()->SaveIfDue(false, NowMs());
    // Event callbacks must not run under the fetch lock.
    if (!applied.changed_flags.empty()) sync.Emit(InternalEvent::kFlagsUpdated, applied.changed_flags);
    if (applied.changed_rbs) sync.Emit(InternalEvent::kRuleBasedSegmentsUpdated, {});
    FetchNewSegments(ctx, applied.segments);
    FetchMissingRuleBasedSegments(ctx, applied.rule_based);
    PushTelemetry t;
    t.kind = PushTelemetry::Kind::kUpdateFromSse;
    t.update = kind;
    ctx.Record(t);
    return true;
}

// Workers do nothing until streaming is up. False when the SDK is stopping.
bool WaitUntilEnabled(Context& ctx) {
    while (!ctx.workers_enabled.load()) {
        if (ctx.stop->WaitFor(Millis(100))) return false;
    }
    return !ctx.stop->StopRequested();
}

// One feature flag notification: an instant update, or a fetch up to its change number.
void ProcessFlagWork(Context& ctx, const FlagWork& work) {
    std::optional<std::int64_t> till;
    std::optional<std::int64_t> rbs_till;
    if (!work.update) {
        till = work.change_number;
    } else {
        ctx.logger.Debug("Processing feature flag update " + std::to_string(work.change_number));
        try {
            if (ApplyInstantUpdate(ctx, *work.update, work.kind)) return;
        } catch (const std::exception& e) {
            ctx.logger.Warning("Could not apply the streamed update " + std::to_string(work.change_number) + " (" +
                               e.what() + "); fetching the changes instead.");
        }
        (work.kind == UpdateFromSse::kSplit ? till : rbs_till) = work.change_number;
    }
    try {
        ctx.sync->SynchronizeSplits(till, rbs_till, true, FetchTrigger::kStreaming);
    } catch (const SyncError& e) {
        if (ctx.stop->StopRequested()) return;
        ctx.logger.Error(e.kind() == SyncError::Kind::kUriTooLong ? "URI too long exception caught, sync failed"
                                                                  : "feature flags sync failed");
    }
}

// Feature flag worker (SplitWorker).
void FlagWorker(const std::shared_ptr<Context>& ctx) {
    while (auto work = ctx->flags.Recv()) {
        if (!WaitUntilEnabled(*ctx)) return;
        Guarded(ctx->logger, "the feature flag worker", [&] { ProcessFlagWork(*ctx, *work); });
    }
}

// Segment worker (SegmentWorker).
void SegmentWorker(const std::shared_ptr<Context>& ctx) {
    while (auto work = ctx->segments.Recv()) {
        if (!WaitUntilEnabled(*ctx)) return;
        ctx->logger.Debug("Processing segment_update: " + work->name);
        Guarded(ctx->logger, "the segment worker", [&] {
            try {
                ctx->sync->segment_feed().SynchronizeOne(work->name, work->change_number);
            } catch (const std::exception& e) {
                ctx->logger.Error("Synchronizing segment " + work->name + " after a streaming update failed (" +
                                  e.what() + "); the next poll tries again.");
            }
        });
    }
}

enum class FetchOutcome { kReached, kBehind, kStopped };

// Fetches the memberships until they reach the notification's change number, bypassing the CDN
// after a few stale answers.
constexpr unsigned kMembershipAttempts = 6;

FetchOutcome FetchMemberships(Context& ctx, MembershipFeed& feed, const MembershipWork& work) {
    constexpr unsigned kAttempts = kMembershipAttempts;
    constexpr unsigned kBypassFrom = 3;
    const auto& timings = ctx.sync->timings();
    Backoff backoff(timings.on_demand_base, timings.segments_on_demand_max);
    for (unsigned attempt = 0; attempt < kAttempts && !ctx.stop->StopRequested(); ++attempt) {
        const std::optional<std::int64_t> till =
            attempt >= kBypassFrom ? std::optional<std::int64_t>(work.change_number) : std::nullopt;
        if (feed.Synchronize(till, true)) {
            // A response without a change number cannot be checked; it is taken as current.
            const auto now = feed.ChangeNumber(work.large);
            if (!now || *now >= work.change_number) return FetchOutcome::kReached;
        }
        if (attempt + 1 < kAttempts && ctx.stop->WaitFor(backoff.NextWait())) return FetchOutcome::kStopped;
    }
    return FetchOutcome::kBehind;
}

// Highest change number handled for each key and namespace (regular, large).
using HandledMemberships = std::map<std::string, std::array<std::int64_t, 2>>;

// Applies or fetches one membership update. False when the SDK is stopping.
bool ProcessMembership(const std::shared_ptr<Context>& ctx, MembershipFeed& feed, const MembershipWork& work,
                       std::int64_t& done) {
    ctx->logger.Debug("Processing membership update " + std::to_string(work.change_number));
    try {
        if (work.delta && feed.ApplyDelta(work.large, work.added, work.removed, work.change_number)) {
            done = work.change_number;
            return true;
        }
        if (work.delay.count() > 0 && ctx->stop->WaitFor(work.delay)) return false;
        switch (FetchMemberships(*ctx, feed, work)) {
            case FetchOutcome::kStopped: return false;
            case FetchOutcome::kReached: {
                done = work.change_number;
                PushTelemetry t;
                t.kind = PushTelemetry::Kind::kUpdateFromSse;
                t.update = UpdateFromSse::kMemberships;
                ctx->Record(t);
                break;
            }
            case FetchOutcome::kBehind:
                ctx->logger.Warning("Segment memberships did not reach change number " +
                                    std::to_string(work.change_number) + " after " +
                                    std::to_string(kMembershipAttempts) +
                                    " attempts; the current memberships are kept until the next poll or update.");
                break;
        }
    } catch (const std::exception& e) {
        ctx->logger.Error(std::string("Synchronizing segment memberships after a streaming update failed (") +
                          e.what() + "); the next poll tries again.");
    }
    return true;
}

// One membership notification. False when the SDK is stopping.
bool HandleMembershipWork(const std::shared_ptr<Context>& ctx, HandledMemberships& handled,
                          const MembershipWork& work) {
    const auto feed = ctx->FeedFor(work.key);
    if (!feed) return true;  // The key is no longer served.
    auto& per_key = handled.try_emplace(work.key, std::array<std::int64_t, 2>{-1, -1}).first->second;
    std::int64_t& done = per_key[work.large ? 1 : 0];
    const std::int64_t stored = feed->ChangeNumber(work.large).value_or(-1);
    if (work.change_number <= std::max(done, stored)) return true;
    return ProcessMembership(ctx, *feed, work, done);
}

// Membership worker (JS `MySegmentsUpdateWorker`): applies instant updates, or fetches the
// memberships after the notification's delay. One highest-handled change number per key and namespace.
void MembershipWorker(const std::shared_ptr<Context>& ctx) {
    HandledMemberships handled;
    while (auto work = ctx->memberships.Recv()) {
        if (!WaitUntilEnabled(*ctx)) return;
        bool keep_going = true;
        Guarded(ctx->logger, "the membership worker", [&] { keep_going = HandleMembershipWork(ctx, handled, *work); });
        if (!keep_going) return;
    }
}

struct Connection {
    std::shared_ptr<std::atomic<bool>> cancel;
    std::thread thread;
};

struct Polling {
    std::shared_ptr<StopSignal> stop;
    std::thread thread;
};

std::shared_ptr<Context> MakeContext(const std::shared_ptr<SyncContext>& sync, const RuntimeConfig& config,
                                     const HttpClient& auth_http, const HttpClient& stream_http,
                                     PushTelemetrySink telemetry, const std::shared_ptr<StopSignal>& stop) {
    const SdkMetadata metadata = SdkMetadata::FromConfig(config);
    Headers headers{{"Accept", "text/event-stream"}};
    for (auto& h : metadata.headers()) headers.push_back(std::move(h));
    headers.emplace_back("SplitSDKClientKey", ClientKey(config.sdk_key));
    // Asked for on every authentication, so a key added later is covered by the next token.
    AuthApi::QueryProvider auth_query = [flavor = config.flavor] {
        Query query;
        flavor->AddAuthQuery(query);
        return query;
    };
    auto ctx = std::shared_ptr<Context>(
        new Context{sync,
                    AuthApi(auth_http, config.urls.auth, metadata, config.logger, std::move(auth_query)),
                    stream_http,
                    config.urls.streaming,
                    std::move(headers),
                    {},
                    {},
                    {},
                    {},
                    std::move(telemetry),
                    stop,
                    config.logger.WithComponent("sync:streaming"),
                    {},
                    config.flavor});
    return ctx;
}

// The polling thread: runs until `stop`. If polling throws, it is started again after a pause.
void RunPolling(const std::shared_ptr<Context>& ctx, Millis flags_every, Millis segments_every, StopSignal& stop) {
    while (!stop.StopRequested()) {
        if (Guarded(ctx->logger, "periodic polling", [&] { ctx->sync->Poll(flags_every, segments_every, stop); })) {
            return;
        }
        if (stop.WaitFor(ctx->sync->timings().push_backoff_base)) return;
    }
}

// Moves the SDK between streaming and polling as the connection reports its status
// (PushManager and the synchronizer's mode switches). Everything runs on the calling thread
// except the connection, the polling loop and the workers.
class Supervisor {
public:
    Supervisor(std::shared_ptr<Context> ctx, const RuntimeConfig& config)
        : ctx_(std::move(ctx)),
          sync_(ctx_->sync),
          stop_(ctx_->stop),
          features_rate_(config.features_refresh_rate),
          segments_rate_(config.segments_refresh_rate),
          backoff_(sync_->timings().push_backoff_base, sync_->timings().push_backoff_max) {}

    // Runs until a stop is requested, then joins everything it started.
    void Run() {
        std::vector<std::thread> workers;
        try {
            workers.push_back(StartThread([ctx = ctx_] { FlagWorker(ctx); }));
            workers.push_back(StartThread([ctx = ctx_] { SegmentWorker(ctx); }));
            workers.push_back(StartThread([ctx = ctx_] { MembershipWorker(ctx); }));
        } catch (const std::system_error&) {
            // Without all three workers the pushed updates cannot be applied: stop the ones that started and
            // let the caller fall back to polling.
            ctx_->flags.Close();
            ctx_->segments.Close();
            ctx_->memberships.Close();
            for (auto& t : workers) t.join();
            throw HttpError(HttpError::Kind::kTransport, "could not start the streaming worker threads");
        }
        Guarded(ctx_->logger, "the streaming supervisor", [&] { StartStream(); });
        while (!stop_->StopRequested() && !terminal_) {
            const auto message = ctx_->status.Recv(Millis(100));
            if (message && message->first == generation_) {
                Guarded(ctx_->logger, "the streaming supervisor", [&] { Handle(message->second); });
            }
        }
        if (terminal_ && !polling_ && !stop_->StopRequested()) {
            // No thread could be started for the polling: this one polls, so synchronization does not stop.
            ctx_->logger.Info("polling on the streaming supervisor thread");
            ReportPolling();
            RunPolling(ctx_, features_rate_, segments_rate_, *stop_);
        }
        while (terminal_ && !stop_->WaitFor(Millis(3'600'000))) {
        }
        StopStream();
        StopPolling();
        ctx_->status.Close();
        ctx_->flags.Close();
        ctx_->segments.Close();
        ctx_->memberships.Close();
        for (auto& t : retired_) t.join();
        for (auto& t : workers) t.join();
    }

private:
    void Handle(core::PushStatus status) {
        switch (status) {
            case core::PushStatus::kUp: OnUp(); break;
            case core::PushStatus::kDown: OnDown(); break;
            case core::PushStatus::kRetryableError: OnRetryableError(); break;
            case core::PushStatus::kNonRetryableError: OnNonRetryableError(); break;
        }
    }

    // A full sync that throws must not keep the SDK from switching between streaming and polling.
    void SyncAll() {
        Guarded(ctx_->logger, "the full synchronization", [&] {
            // SyncAll warns per failed attempt and leaves a long URI to its caller.
            if (sync_->SyncAll(true) == SyncAllResult::kUriTooLong) {
                ctx_->logger.Error("URI too long exception caught, sync failed");
            }
        });
    }

    void OnUp() {
        StopPolling();
        SyncAll();
        ctx_->workers_enabled.store(true);
        streaming_since_ = Clock::now();
        sync_->health().SetMode(SyncMode::kStreaming);
        ctx_->logger.Info("streaming up and running. disabling periodic fetching.");
        ctx_->RecordEvent(StreamingEventType::kSyncModeUpdate, event_data::kSyncModeStreaming);
    }

    void OnDown() {
        streaming_since_.reset();
        ctx_->workers_enabled.store(false);
        SyncAll();
        SetPolling();
        ctx_->logger.Info("streaming temporarily down. starting periodic fetching");
    }

    void OnRetryableError() {
        if (streaming_since_ && Clock::now() - *streaming_since_ >= std::chrono::minutes(1)) backoff_.Reset();
        streaming_since_.reset();
        ctx_->workers_enabled.store(false);
        StopStream();
        SyncAll();
        SetPolling();
        const Millis wait = backoff_.NextWait();
        ctx_->logger.Info("error in streaming. restarting flow in " + std::to_string(wait.count()) + " ms");
        if (!stop_->WaitFor(wait)) StartStream();
    }

    void OnNonRetryableError() {
        ctx_->workers_enabled.store(false);
        StopStream();
        SyncAll();
        SetPolling();
        ctx_->logger.Info("non-recoverable error in streaming. switching to polling.");
        terminal_ = true;
    }

    void StartStream() {
        ++generation_;
        auto cancel = std::make_shared<std::atomic<bool>>(false);
        const std::uint64_t generation = generation_;
        try {
            // The thread starts first and the aggregate is built after: when the start throws, GCC 11 does not destroy
            // an already initialized member of a braced initializer (it leaked `cancel`).
            std::thread thread =
                StartThread([ctx = ctx_, generation, cancel] { HandleConnection(ctx, generation, cancel); });
            stream_ = Connection{cancel, std::move(thread)};
        } catch (const std::system_error&) {
            ctx_->logger.Error("Could not start the streaming connection thread; switching to polling.");
            ctx_->workers_enabled.store(false);
            terminal_ = true;
            SetPolling();
        }
    }

    void StopStream() {
        if (!stream_) return;
        stream_->cancel->store(true);
        Retire(std::move(stream_->thread));
        stream_.reset();
    }

    void StopPolling() {
        if (!polling_) return;
        polling_->stop->RequestStop();
        Retire(std::move(polling_->thread));
        polling_.reset();
    }

    // Polling mode is reported only while something polls. When the polling thread cannot be started, the mode is
    // left as it was, and a terminal supervisor polls on its own thread (see Run).
    void SetPolling() {
        if (!polling_) {
            auto child = stop_->Child();
            try {
                // Started before the aggregate is built, for the same reason as in StartStream.
                std::thread thread = StartThread(
                    [ctx = ctx_, child, f = features_rate_, s = segments_rate_] { RunPolling(ctx, f, s, *child); });
                polling_ = Polling{child, std::move(thread)};
            } catch (const std::system_error&) {
                ctx_->logger.Error("Could not start the polling thread; synchronization is paused.");
                return;
            }
        }
        ReportPolling();
    }

    void ReportPolling() {
        sync_->health().SetMode(SyncMode::kPolling);
        ctx_->RecordEvent(StreamingEventType::kSyncModeUpdate, event_data::kSyncModePolling);
    }

    // Ended threads are joined a few at a time, so reconnects do not pile them up.
    void Retire(std::thread thread) {
        retired_.push_back(std::move(thread));
        while (retired_.size() > 4) {
            retired_.front().join();
            retired_.erase(retired_.begin());
        }
    }

    std::shared_ptr<Context> ctx_;
    std::shared_ptr<SyncContext> sync_;
    std::shared_ptr<StopSignal> stop_;
    Millis features_rate_;
    Millis segments_rate_;
    Backoff backoff_;
    std::uint64_t generation_ = 0;
    std::optional<Connection> stream_;
    std::optional<Polling> polling_;
    std::vector<std::thread> retired_;
    std::optional<Clock::time_point> streaming_since_;
    bool terminal_ = false;
};

}  // namespace

void RunStreaming(const std::shared_ptr<SyncContext>& sync, const RuntimeConfig& config, const HttpClient& auth_http,
                  const HttpClient& stream_http, PushTelemetrySink telemetry, const std::shared_ptr<StopSignal>& stop) {
    Supervisor(MakeContext(sync, config, auth_http, stream_http, std::move(telemetry), stop), config).Run();
}

}  // namespace split::runtime
