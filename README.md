# Harness FME C++ SDK

Native C++ SDK for Harness Feature Management & Experimentation. It does not link the Rust SDK. The Rust code is the reference the implementation is translated from, and the conformance suite is the check.

The native client, factory and manager support server evaluation, impression and event delivery, localhost and Redis consumer modes, and an explicit client-side device mode.

**Choose the mode explicitly.** The default uses a server-side SDK key on trusted servers. Creating a `split::client_side::SplitFactory` with a key selects local evaluation for that identity (and any others you ask the factory for) and requires a **client-side SDK key**. Never embed a server-side key on a device. The SDK cannot determine credential scope from the key string; choosing the correct credential is the application's responsibility.

Device mode has streaming updates (with polling fallback), and a persistent on-disk cache. It is verified against mock servers, the conformance suite and the staging service on macOS arm64 and in a Linux arm64 container; it has **not** been verified on RDK/EntOS device hardware, so qualify it on the target before production. It downloads flag rules, not full segment member lists. Thin/remote evaluation is not implemented.

**Two entry points, one engine.** Like the Dart SDK, each flavor has its own namespace and header, and both call their factory `SplitFactory`:

| | `#include <split/server_side.hpp>` | `#include <split/client_side.hpp>` |
|---|---|---|
| Namespace | `split::server_side` | `split::client_side` |
| SDK key | server-side | client-side |
| Client | `factory.client()`; the key is passed on every call | `factory.client()` and `factory.client(key)`; each client is bound to its key |
| Rules and segments | downloads flags and every referenced segment | downloads flags and the memberships of each served key |

Both share the same evaluator, sync, impressions and delivery internals. These two factories are the whole public API.

**Status: beta.** The examples below install the 0.3.0 release. The SDK and its package metadata are versioned independently; see [`versions/README.md`](versions/README.md).

## Installation

Choose one installation method:

| Method | Best for | What you get |
| --- | --- | --- |
| [vcpkg](#option-1-vcpkg-with-the-harness-fme-registry) | Released packages and managed dependencies | `find_package(split-client-side)` and `split::client_side` |
| [CMake FetchContent](#option-2-cmake-fetchcontent-from-a-release-tag) | Pinning the SDK source directly in a CMake project | The same targets, without a separate install step |
| [Build and install a tag](#option-3-build-and-install-a-release-tag) | Installing the SDK into a prefix for one or more CMake projects | CMake packages under your chosen install prefix |

### Installation requirements

- A C++17 compiler. C++20 is also supported; GCC 11 or newer is tested.
- CMake 3.24 or newer.
- Git when installing from a tag.
- A Harness FME **client-side** SDK key at runtime for the client-side SDK. A server-side key does not work with it. You do not need an SDK key to compile or link your application.
- libcurl and zlib development files for a source build. vcpkg manages third-party dependencies for you. See [Requirements](#requirements) for the complete source-build dependency list.

The SDK builds static libraries by default. For a shared-library source build on Linux or macOS, add `-DBUILD_SHARED_LIBS=ON`.

### Option 1: vcpkg with the Harness FME registry

The Harness packages are currently installed from the Harness FME registry, not Microsoft's default registry. Microsoft vcpkg supplies third-party dependencies such as curl and zlib.

#### 1. Install vcpkg

Skip this step if you already have vcpkg. These commands use the tested vcpkg release, 2026.10.16:

```sh
git clone --depth 1 --branch 2026.10.16 https://github.com/microsoft/vcpkg.git
./vcpkg/bootstrap-vcpkg.sh -disableMetrics
export VCPKG_ROOT="$PWD/vcpkg"
```

#### 2. Configure the registry

Create `vcpkg-configuration.json` in your application's root directory:

```json
{
  "default-registry": {
    "kind": "git",
    "repository": "https://github.com/microsoft/vcpkg",
    "baseline": "9eec002df1cd109f8f104cd966a763daf9751489"
  },
  "registries": [
    {
      "kind": "git",
      "repository": "https://github.com/splitio/split-vcpkg-registry",
      "baseline": "9cc23f840a5d5dc6a17c45f5a72a8652b5e04cbd",
      "packages": [
        "split-commons",
        "split-client-side"
      ]
    }
  ]
}
```

The Harness registry baseline above contains `split-commons` and `split-client-side` 0.3.0. The `packages` list tells vcpkg which registry owns each package; it does not install every package in the list. Your application's `vcpkg.json` selects what to install. `split-commons` is included because it is a dependency of `split-client-side`.

#### 3. Declare and link the SDK

Create `vcpkg.json` beside `vcpkg-configuration.json`:

```json
{
  "dependencies": [ "split-client-side" ]
}
```

Create or update `CMakeLists.txt`:

```cmake
cmake_minimum_required(VERSION 3.24)
project(my_app LANGUAGES CXX)

find_package(split-client-side CONFIG REQUIRED)

add_executable(my_app main.cpp)
target_compile_features(my_app PRIVATE cxx_std_17)
target_link_libraries(my_app PRIVATE split::client_side)
```

`split::client_side` carries the include paths, libraries, and transitive dependencies. You do not need a separate `find_package(split-commons)`.

#### 4. Configure and build

```sh
cmake -S . -B build -DCMAKE_BUILD_TYPE=Release \
  -DCMAKE_TOOLCHAIN_FILE="$VCPKG_ROOT/scripts/buildsystems/vcpkg.cmake"
cmake --build build --parallel
```

The first configure downloads and builds dependencies, so it can take several minutes. Later builds can reuse vcpkg's binary cache. Add `-DCMAKE_CXX_STANDARD=20` to the configure command to build as C++20.

### Option 2: CMake FetchContent from a release tag

Use this when your project should fetch the SDK source itself. Pin `GIT_TAG` to a release tag rather than following a moving branch.

Add the following to your application's `CMakeLists.txt`:

```cmake
cmake_minimum_required(VERSION 3.24)
project(my_app LANGUAGES CXX)

include(FetchContent)

set(SPLIT_BUILD_TESTS OFF CACHE BOOL "" FORCE)
set(SPLIT_SERVER_SIDE OFF CACHE BOOL "" FORCE)
set(SPLIT_CLIENT_SIDE ON CACHE BOOL "" FORCE)
set(SPLIT_FETCH_DEPENDENCIES ON CACHE BOOL "" FORCE)
set(SPLIT_WARNINGS_AS_ERRORS OFF CACHE BOOL "" FORCE)

FetchContent_Declare(split_cpp_client
    GIT_REPOSITORY https://github.com/splitio/cpp-client.git
    GIT_TAG split-client-side-v0.3.0
    GIT_SHALLOW TRUE)
FetchContent_MakeAvailable(split_cpp_client)

add_executable(my_app main.cpp)
target_compile_features(my_app PRIVATE cxx_std_17)
target_link_libraries(my_app PRIVATE split::client_side)
```

Then configure and build normally:

```sh
cmake -S . -B build -DCMAKE_BUILD_TYPE=Release
cmake --build build --parallel
```

CMake clones the tag during the first configure. `SPLIT_FETCH_DEPENDENCIES=ON` downloads pinned dependencies that are not already installed. libcurl and zlib are still required on the system. To upgrade the SDK, change `GIT_TAG` and reconfigure.

### Option 3: Build and install a release tag

Use this when you want to install the SDK once and consume it from several CMake projects.

#### 1. Check out and install the client-side SDK

```sh
git clone --depth 1 --branch split-client-side-v0.3.0 \
  https://github.com/splitio/cpp-client.git

cmake -S cpp-client -B cpp-client-build \
  -DCMAKE_BUILD_TYPE=Release \
  -DCMAKE_INSTALL_PREFIX="$PWD/split-sdk" \
  -DSPLIT_BUILD_TESTS=OFF \
  -DSPLIT_SERVER_SIDE=OFF \
  -DSPLIT_CLIENT_SIDE=ON \
  -DSPLIT_WARNINGS_AS_ERRORS=OFF
cmake --build cpp-client-build --parallel
cmake --install cpp-client-build
```

The install contains `split-commons` and `split-client-side`; the server-side product is excluded. Keep dependency fetching enabled (the default) unless you have installed all source-build dependencies yourself.

#### 2. Consume the installed package

Use this `CMakeLists.txt` in your application:

```cmake
cmake_minimum_required(VERSION 3.24)
project(my_app LANGUAGES CXX)

find_package(split-client-side CONFIG REQUIRED)

add_executable(my_app main.cpp)
target_compile_features(my_app PRIVATE cxx_std_17)
target_link_libraries(my_app PRIVATE split::client_side)
```

Point CMake at the install prefix:

```sh
cmake -S . -B build -DCMAKE_BUILD_TYPE=Release \
  -DCMAKE_PREFIX_PATH="$PWD/split-sdk"
cmake --build build --parallel
```

To install to a system location such as `/opt/split-sdk`, use that as `CMAKE_INSTALL_PREFIX` and `CMAKE_PREFIX_PATH`; administrator permissions may be required. To upgrade, repeat the installation with a newer release tag.

### Using the server-side SDK instead

The installation flow is the same. Substitute the values for the product you need:

| | Client-side | Server-side |
| --- | --- | --- |
| vcpkg dependency | `split-client-side` | `split-server-side` |
| Add to the registry `packages` list | `split-client-side` | `split-server-side` |
| Release tag | `split-client-side-v0.3.0` | `split-server-side-v0.3.0` |
| CMake package | `split-client-side` | `split-server-side` |
| CMake target | `split::client_side` | `split::server_side` |
| Runtime credential | Client-side SDK key | Server-side SDK key |

Keep `split-commons` in the registry `packages` list for either product. When building from source, set the option for the product you want to `ON` and the other to `OFF`.

### Installation troubleshooting

- **A Split package is not found by vcpkg:** check that `vcpkg-configuration.json` and `vcpkg.json` are beside each other, that the registry baseline is a Harness registry commit, and that each Harness package and its transitive `split-commons` dependency are in the registry `packages` list.
- **`find_package` cannot find an installed SDK:** pass the same install prefix through `CMAKE_PREFIX_PATH`, and confirm that the requested product was built and installed.
- **The SDK reports an authentication error:** check that the credential type matches the product. In particular, the client-side SDK requires a client-side key.
- **Evaluations return `control` or an OpenFeature default:** wait for readiness. The client-side SDK is asynchronous; use `IsReady()` or the `kSdkReady` and `kSdkReadyTimedOut` events.
- **You need more diagnostics:** set `SPLIT_LOG_LEVEL=debug`, or use `Config::set_log_level(split::LogLevel::kDebug)`. See [Logging](#logging).

For the OpenFeature provider and a complete provider installation example, see the [Harness FME registry install guide](https://github.com/splitio/split-vcpkg-registry/blob/main/docs/install-guide.md).

## Usage

```cpp
#include <split/server_side.hpp>

auto factory = split::server_side::SplitFactory::Create("YOUR_SDK_KEY");  // never throws
factory.BlockUntilReady(std::chrono::seconds(10));                         // throws SdkError(kTimeout)
auto client = factory.client();

split::Attributes attributes{{"plan", std::string("premium")}};
if (client.GetTreatment("user-1", "new_checkout", attributes) == "on") {
    // new checkout
}
client.Track("user-1", "user", "checkout", 42.0);
factory.Destroy();  // flushes impressions, events and telemetry
```

**Attributes, options and properties.** Every evaluation call takes `const Attributes&` and `const EvaluationOptions&`, and `Track` takes `const Properties&`, all optional: pass a variable or an inline `{{"plan", "pro"}}`, or omit the argument (`{}` says the same). There is no pointer form, so `nullptr` and `&attributes` do not compile.

**Errors.** `Create(...)` never throws, as in the Dart SDK: for an invalid key or configuration it logs the error once and returns a factory that does nothing (`IsDestroyed()` is true, evaluations return control, `Track` returns false, nothing is sent), so the application starts whatever the SDK does. The constructors throw `split::SdkError` instead, and `TryCreate(...)` returns a `split::CreateResult` holding the factory or the error and never throws, for a host that wants the reason without exceptions. `BlockUntilReady` on a server-side factory throws `split::SdkError(kTimeout)` when the SDK is not ready in time. The client-side SDK is asynchronous, like Dart and JavaScript: use `IsReady()` and the events. An invalid key passed to `client(key)` logs an error and returns a client that does nothing.

The SDK key `localhost` reads definitions from `Config::set_split_file` (JSON, YAML or the legacy `.split` format) and sends nothing. Evaluation uses local memory in standalone and localhost modes. Redis and pluggable consumers perform storage I/O during evaluation, so their latency depends on the backend. Evaluation errors return control or a configured fallback rather than throwing.

### Client-side devices

The same treatments, configs, details, attributes, flag sets and tracking API, with the key bound to the client:

```cpp
#include <split/client_side.hpp>

auto factory = split::client_side::SplitFactory::Create(client_side_sdk_key, "device-1");
auto client = factory.client();
client.On(split::SdkEvent::kSdkReady, [](auto, auto) { /* flags are ready */ });   // no blocking wait, as in Dart and JS
client.On(split::SdkEvent::kSdkReadyTimedOut, [](auto, auto) { /* Config::set_ready_timeout passed */ });
auto treatment = client.GetTreatment("new_checkout");   // control until ready; IsReady() polls

// Another identity on the same factory, connection and streaming channel.
auto guest = factory.client("guest-7");
guest.On(split::SdkEvent::kSdkReady, [](auto, auto) { /* this key's memberships are loaded */ });
auto t = guest.GetTreatment("new_checkout");
guest.Destroy();     // stop serving guest-7
factory.Destroy();
```

With a device cache and the cache-ready event, a typical start looks like this:

```cpp
#include <split/client_side.hpp>

split::client_side::Config config;
config.set_device_cache_directory("/var/lib/myapp/split");     // persist state across restarts

auto factory = split::client_side::SplitFactory::Create(client_side_sdk_key, "device-1", config);
auto client = factory.client();
client.On(split::SdkEvent::kSdkReadyFromCache, [](auto, auto) { /* serve flags from the last session */ });
split::Attributes attributes{{"firmware", std::string("2.4.1")}};
auto treatment = client.GetTreatment("new_checkout", attributes);   // attributes are passed per call
client.Track("user", "checkout", 42.0);
client.Flush();                                               // push impressions/events now
factory.Destroy();
```

- **Several keys, one factory** (as in the Dart, JavaScript and Java client SDKs). `factory.client()` is the key the factory was created with; `factory.client(key)` starts serving another key and returns at once. Flags, connection and streaming channel are shared; memberships, readiness and events are per key (no limit on the number of keys, as in Dart and JavaScript). A key is ready when the flags and **its own** memberships are loaded; before that its client returns control and records an impression labeled `not ready`, with readiness available through its events and `IsReady()`. `kSdkReady`, `kSdkReadyTimedOut` and `kSdkUpdate` are delivered per key: a membership change of one key does not wake another key's `kSdkUpdate`; a flag change wakes all. The first key is the only one persisted in the device cache. `Destroy()` on any client flushes and permanently destroys that client without destroying the factory or its other clients. Streaming renews its token whenever the set of keys changes. A key's memberships are fetched in the background with a retry, so a key whose fetch fails does not hold the others back.
- The first key is `factory.client().key()`. A client evaluates and tracks for its own key only.
- To end an identity completely, destroy its client or the factory; a handle to a destroyed client returns control, and requesting the same full key again does not revive it.
- Flags come from `/splitChanges`; regular and large-segment memberships come from `/memberships/{encoded-key}`. Device mode never requests `/segmentChanges` or `/largeSegmentDefinition`. Readiness requires successful flag and membership synchronization.
- Device updates use streaming (client-side auth with `users=<key>`; SSE at `/sse`) with polling fallback. Flag, rule-based-segment and membership notifications (all four membership strategies, gzip/zlib payloads, per-key delay) are handled; polling uses `features_refresh_rate` for flags and `segments_refresh_rate` for memberships (both 60 s unless set, on both factories). A failed first sync is retried with a wait that doubles from 2 s up to 60 s, randomized, so a device with no network at boot recovers within about a minute of the network returning. Set `streaming_enabled=false` for polling only. The `/sse` endpoint and `users=` parameter follow the Harness client SDKs and have been checked against staging, not production. Machine name and IP reporting are disabled, even if configured explicitly. Redis, pluggable consumers and the localhost key are incompatible with device mode.
- Successful in-memory data remains usable during a network outage. With `Config::set_device_cache` set, flags, rule-based segments and memberships are saved to a single owner-only file (`split-cache-<hash>.json`, atomic writes, keyed by a hash of SDK key, device key and flag sets; keys are never stored). A restart loads it, fires `kSdkReadyFromCache` and evaluates immediately while the first sync runs. The cache expires after `expiration` (default 240 h, minimum 24 h) and `clear_on_init` wipes it at most once per 24 h. Without a cache, cold starts require connectivity. Before readiness, evaluation returns control or the configured fallback. Failed membership refreshes retain the last successful snapshot.
- Rules and targeting definitions are downloaded to the device. Confirm this is acceptable before deployment; local evaluation does not keep rules secret. Attributes are evaluated locally, but impression listeners receive the evaluation attributes and tracking properties are sent when supplied.

[`examples/device`](examples/device) is a networked C++20 consumer using a credential file rather than a command-line key. Build it against the installed native SDK; OpenFeature and Redis are not required. Running it contacts FME and generates impressions, so use an approved test environment.

Configure with `cmake -S examples/device -B build-device-sample -DCMAKE_PREFIX_PATH=/opt/split-sdk`, then build with `cmake --build build-device-sample`. Set `SPLIT_DEVICE_SDK_KEY_FILE` to a protected client-side credential file and `SPLIT_DEVICE_MATCHING_KEY` to the approved test identity, then run `build-device-sample/split_device_sample FLAG_NAME`.

#### Where the client-side SDK differs from the documentation or the other SDKs

Each difference is on purpose. `docs/client-side-docs-conformance.md` has the full review.

- **429 and 408 are retried** like a 5xx, as the Dart SDK does. The Thin clients spec lists 429 as not retried, but it is written for the remote-evaluator thin client; a local-evaluation SDK that gives up on "too many requests" leaves the device without data.
- **Device queue and push defaults** are 10,000 impressions, 10,000 events, an event push every 10 s and no separate first-push window. JavaScript and mobile use 30,000 impressions, 500 (JS) or 10,000 (mobile) events and 60 s (JS, Dart) or 1800 s (mobile) pushes. The smaller bounds fit device memory; the short period sends data from short-lived sessions soon.
- **A failed impressions or events batch is retried once, then dropped**, as in Dart and JavaScript. It is put back and sent again on the next scheduled run; if that fails too it is dropped with a warning. A permanent 4xx (other than 401, 403, 408 and 429) drops it at once; 401 and 403 follow the retry-once-then-drop path. A device that is offline for about two push or refresh periods loses the failed batch (the device default for events is a 10 s push, so about 20 s). `Destroy()` and `Flush()` still try the queued data and leave failures queued. A full queue also drops data.
- **No blocking wait on the client side.** Like the Dart and JavaScript client SDKs, the client-side SDK is asynchronous: use `On(kSdkReady)` / `On(kSdkReadyTimedOut)` (`Config::set_ready_timeout`) or poll `IsReady()`. `BlockUntilReady` exists only on `server_side::SplitFactory`, as in Go, Java, Python and Ruby.
- **`SplitSDKClientKey` is sent on the SSE stream only** (header and URL), not on REST calls, as in the Python and Rust SDKs this one follows. The Dart, Go and Java clients do not mention it, and it is not checked against the live service.
- **Late handlers are replayed the readiness events they missed**: `kSdkReady` and `kSdkReadyFromCache` once fired, `kSdkReadyTimedOut` only while the key is not ready, and never `kSdkUpdate`. Each late handler is called alone, in registration order after the earlier ones. The JavaScript documentation says a listener attached afterwards is never called; the SDK events specification and Dart replay, and this SDK follows them.
- **`server_side::SplitClient::Destroy()` destroys the whole factory.** Dart's server-side client only flushes and closes itself, but here the server-side client is a thin view over the factory, so there is nothing smaller to destroy; the Java and Go clients' `destroy()` behave the same way. The key-bound `client_side::SplitClient` does what Dart's client does and ends only its own key.
- **No signal handler is installed.** The Dart server-side SDK installs SIGTERM and SIGINT handlers by default that destroy the factory. A C++ library that replaced a process-wide handler would take over a decision that belongs to the application, so call `Destroy()` from your own handler (from a thread the handler starts, not the signal context) or before `main` returns. Until `Destroy()` the queued impressions and events of a killed process are lost.
- **Several handlers per event** are kept and called in registration order; a handler that throws is logged and does not stop the others. `kSdkReady` and `kSdkReadyFromCache` carry `initial_cache_load` and `last_update_timestamp`, and `kSdkUpdate` for a membership or segment change carries `kSegmentsUpdate` with no names (see `EventMetadata`).

### Lifecycle and processes

Keep one factory per SDK key per process in server mode, or per SDK key and first key in device mode (add other identities with `factory.client(key)` rather than another factory), and share its client and manager handles. Call `factory.Destroy()` at shutdown to flush queued data and stop background work. Event handlers and the impression listener run on one SDK thread. A callback that captures a client, manager or factory can keep the SDK alive; dropping external handles is not enough in that case. Explicit `Destroy()` releases the registered callbacks and breaks these ownership cycles.

Forking after SDK initialization is not supported for the inherited factory, but it is safe. Only the forking thread exists in the child, so the SDK's background threads are gone there. The SDK detects this (through a `pthread_atfork` handler): every call on a factory, client or manager inherited through a fork returns `control` (or the configured fallback), false or "not ready", and logs once that the factory was created before `fork()`. The inherited factory never hangs, crashes or terminates the child, and the child never tries to stop threads it does not have. To use the SDK in a child, create a new factory there **after** the fork; that factory works normally. The parent is not affected. POSIX only. The SDK does not revive an inherited factory in the child.

In server standalone mode, readiness follows successful flag synchronization; segment fetch failures are logged and retried separately. In device mode, initial memberships must succeed as well. With synchronization enabled, a failed initial fetch leaves the SDK not ready but keeps background recovery running, even when `retry_enabled=false` disables the initial retry loop. With `sync_enabled=false`, there is no later polling or streaming recovery.

An initial HTTP 414 means the flag-set filter makes the request URI too long. Synchronization stops and the SDK stays not ready. Configure fewer or shorter flag sets and recreate the factory. Split Proxy spec fallback from 1.3 to 1.1 is retried after 24 hours; returning to 1.3 requests a full snapshot before replacing definitions. This reset behavior has mock-server coverage, not validation against a real proxy.

A localhost YAML file lists a treatment per flag, optionally for given keys and with a configuration (see [`examples/offline/flags.yaml`](examples/offline/flags.yaml)):

```yaml
- new_checkout:
    treatment: "on"
    keys: "user-1"
    config: "{\"button\": \"green\"}"
- new_checkout:
    treatment: "off"
```

Consumer mode reads flags and segments that the Split Synchronizer writes to Redis, and writes impressions and events back. Choose Redis with the `set_redis_*` setters on `server_side::Config` (`set_redis_host`, `set_redis_url`, `set_redis_sentinels` or `set_redis_cluster_nodes`) instead of syncing over HTTP. It needs a build with `SPLIT_REDIS=ON`, the default. `Config::set_storage_wrapper` does the same over a store you implement (`split::StorageWrapper` in `split/storage.hpp`).

Consumer delivery is not exactly once. A failed write is retried once only when the backend reports that it did not take effect. A batch that may have been partly or fully stored is not replayed; uncertain impression counts and unique keys are not restored. This avoids duplicate retries but can lose analytics. A `StorageWrapper` must only throw from a write when that call did not take effect; throwing after a successful write can still cause duplicates on retry.

Storage I/O limits in consumer mode:

- `Config::set_redis_socket_timeout` bounds each socket wait (the TLS handshake and each command), not a whole call. One call may connect, retry and follow Cluster `MOVED` or `ASK` redirections, so it can take several timeouts.
- `Config::set_flush_timeout` applies to each of the two flush phases of `Destroy()` (the delivery thread ending, then the final flush), so `Destroy()` may take up to about twice `flush_timeout` plus the time to join threads; it is not a total shutdown limit; it cannot cancel a backend call already in progress. Redis socket waits have their own timeouts. A `StorageWrapper` must bound its own I/O, because the SDK cannot interrupt it.

### Logging

By default the SDK writes WARN and ERROR lines to stderr. Set the level with `Config::set_log_level` (`kDebug`, `kInfo`, `kWarning`, `kError` or `kNone`), or override it without a rebuild with the `SPLIT_LOG_LEVEL` environment variable (`debug`, `info`, `warn`, `error` or `none`). The level applies to every destination. To change it while the application runs, for example to turn on DEBUG while a problem is happening and back off afterwards, call `factory.SetLogLevel(split::LogLevel::kDebug)`; it wins over both settings, takes effect on every thread at once, applies to that factory only, and `factory.log_level()` returns the level in effect.

```text
2026-12-19T10:15:02.123Z WARN  [split#1] [tid 4242] sync:streaming: Streaming connection failed (...); polling covers the gap until it reconnects.
```

Each line has a UTC timestamp, the level, the factory (`split#N`, so several factories in one process can be told apart), the thread and a component: `factory`, `client`, `sync`, `sync:flags`, `sync:auth`, `sync:streaming`, `http`, `delivery`, `cache`, `events`, `status`, `config`, and `consumer`, `localhost`, `redis` or `pluggable` on the server side.

To send the lines to your own logging system, register `Config::set_log_handler`. It receives a `split::LogRecord` with the level, time, component, message, factory id and thread id as separate fields, plus a `code` field reserved for stable message numbers (0 on every line in this release). `Config::set_logger` receives the level and the text instead. A handler takes precedence over a logger, and an exception thrown by either is dropped.

What each level adds:

- **ERROR**: something failed and data or functionality is affected, for example a rejected SDK key, a feature flag that could not be parsed, or impressions dropped after a failed retry.
- **WARN**: something failed and the SDK is recovering, for example a failed fetch that will be retried, a streaming connection that fell back to polling, or the ready timeout. Also calls that cannot answer as intended: invalid input, a feature flag that does not exist once the SDK is ready, a flag set outside the configured filter or with no feature flags, or a `Track` traffic type that no flag uses.
- **INFO**: lifecycle. The factory's effective configuration, with the SDK key masked to its last four characters and proxy credentials removed. The environment (OS and version, CPU architecture and count, compiler, C++ standard library, libc, and libcurl, TLS and zlib versions). Readiness and how long it took, the sync mode, every applied feature flag change with its change number, kills, consent changes, destroy and how long it took, and a status line at each telemetry interval (hourly by default).
- **DEBUG**: every HTTP request and response with its status, latency and size; segment and membership updates; client creation and removal.

At the default level these INFO lines are hidden, so the factory writes the environment and its configuration once, just before its first WARN or ERROR line and at that line's level. Every problem report then names the platform and settings, and a run with no problems writes nothing.

The logs never contain the SDK key (only its last four characters), matching or bucketing keys, attribute or property values, segment members, header values, certificates, proxy credentials, this machine's host name, IP addresses or user name, or the text of exceptions thrown by application callbacks (event handlers, the impression listener, a storage wrapper). The configured service and storage addresses do appear, so a connection error says where it was going, but a custom service URL shows only its scheme, host and port, and DEBUG request lines replace query strings with `?<redacted>`. Evaluations before the SDK is ready log at most one warning every 10 seconds, and in consumer mode each kind of failed storage read logs at most one error every 10 seconds; the next line written says how many were suppressed.

### Configuration safeguards

`Config::set_impressions_queue_size` and `Config::set_events_queue_size` must be greater than zero. A zero value logs a warning and uses the default capacity of 10,000; it does not select an unbounded queue. The impression listener uses the sanitized impressions capacity too.

Device HTTP responses are limited to `Config::set_device_max_response_bytes` (8 MiB by default, greater than zero), measured after decompression. Oversized responses fail without replacing cached state. This is a response-content bound, not a total SDK heap budget; parsed rules, queues and snapshots need additional memory. Qualify the chosen limit and queue sizes against the actual device and flag environment.

Device mode uses a 500-entry impression deduplication cache instead of the server's 500,000 entries. Failed event batches are bounded by both queue capacity and the event-byte limit; restored impression counts and unique-key batches also have limits. Analytics can be dropped when these limits are reached, so delivery is not lossless during a prolonged outage. These safeguards do not replace measurement against the customer's memory and reporting budgets. Library size and memory numbers are in [`docs/building-for-devices.md`](docs/building-for-devices.md#footprint--size).

An explicit HTTP proxy URL must start with `http://` or `https://`. Invalid proxy configuration makes factory construction fail with `SdkError` (Start) when the HTTP runtime starts; it is not silently ignored.

### OpenFeature

The provider lives in the separate [`split-openfeature-provider-cpp-client`](https://github.com/splitio/split-openfeature-provider-cpp-client) repository. Install `split-openfeature-client` with vcpkg and link `split::openfeature_client`; vcpkg brings in `split-client-side`, `split-commons`, `openfeature-cpp-sdk`, and the provider's other dependencies.

The provider API is `split::client_side::OpenFeatureProvider` from `<split/openfeature/client_side.hpp>`. For complete installation and evaluation instructions, use the [Harness FME registry install guide](https://github.com/splitio/split-vcpkg-registry/blob/main/docs/install-guide.md).

## CMake package details

The [installation methods](#installation) above provide the same product targets. `split::commons` holds what both products share (evaluation, synchronization, streaming, recording) and is linked for you. `split::server_side` adds localhost mode, consumer mode (Redis and storage wrappers), and segment definitions. `split::client_side` adds per-key memberships, the persistent cache, and several keys per factory. Link the product you use: a program that links only `split::client_side` carries none of the server-side code, and a build test (`split_link_*`) checks that the other product's symbols are absent. Linking both into one program works too. In the build tree (`add_subdirectory`, `FetchContent`) `split::sdk` is shorthand for both; it is not installed. A product can be left out of the build with `-DSPLIT_SERVER_SIDE=OFF` or `-DSPLIT_CLIENT_SIDE=OFF` (the tests need both).

Like the Dart SDK's three packages, each library is its own CMake package with its own version (`versions/`): `split-commons` (`lib/cmake/split-commons`, the shared headers in `include/split`, the licence and notices), `split-server-side` (`include/split/server_side.hpp`, `include/split/server_side/`) and `split-client-side` (`include/split/client_side.hpp`, `include/split/client_side/`). Both product packages depend on `split-commons` at the version they were built against. `find_package(split-server-side CONFIG REQUIRED)` fails when that product was not built or not installed.

Conan 2 recipes and vcpkg overlay ports for building this checkout are in [`packaging/`](packaging/README.md). For released vcpkg packages, use the [Harness FME registry](#option-1-vcpkg-with-the-harness-fme-registry) instead of the overlay ports.

The install has one component per library (`commons`, `server_side`, and `client_side`), so a product can be installed without the other: `cmake --install build --component commons` followed by `--component server_side`. `tools/package-release.sh commons build` creates the commons archive, and `tools/package-release.sh server_side build` (or `client_side`) creates a separate product archive with a checksum and a `MANIFEST.txt` that records the required commons version. Install the commons and product archives separately and expose both prefixes through `CMAKE_PREFIX_PATH`. Each archive contains only its named component.

- **Static** (the default). Consumers also link the SDK's dependencies; the package config finds libcurl, zlib and Threads (and OpenSSL with Redis TLS) on the consumer's machine. PCRE2 and hiredis, when the build downloaded them, are installed with the package in `lib/split-sdk/` so they cannot shadow a system copy; when the build used installed copies, the package config finds those again.
- **Shared** (`-DBUILD_SHARED_LIBS=ON`). The dependencies are linked into the library, and consumers need nothing else at build time. Linux and macOS only: the public API has no Windows export annotations yet.
- **Without installing**, `add_subdirectory` or `FetchContent` of this repository gives the same `split::commons`, `split::server_side`, `split::client_side` and `split::sdk` targets.
- **Third-party notices** are installed in `share/doc/split-sdk/third-party`. Each dependency the build downloaded and put in the package (nlohmann/json, PCRE2 and hiredis) gets its upstream licence files, unchanged, in a directory of its own. `THIRD-PARTY.txt` lists those and the dependencies used from the system (libcurl, zlib, OpenSSL, and nlohmann/json, PCRE2 or hiredis when an installed copy was used). The package does not include notices for system dependencies, so whoever distributes a build must supply them.
- **Shared dependency symbols:** on Linux and macOS, statically linked PCRE2 and hiredis (including hiredis SSL and SDS) remain private to the shared SDK. Their symbols are not exported or rebound to another copy loaded by the application. Dynamically linked system dependencies remain separate shared libraries; this isolation does not apply to them.

The SDK's CMake options:

| Option | Default | Effect |
|---|---|---|
| `BUILD_SHARED_LIBS` | `OFF` | Shared instead of static library |
| `SPLIT_SERVER_SIDE` | `ON` | The server-side SDK (`split::server_side`); the tests need both products |
| `SPLIT_CLIENT_SIDE` | `ON` | The client-side SDK (`split::client_side`) |
| `SPLIT_REDIS` | `ON` | Redis consumer mode (hiredis), part of the server-side SDK |
| `SPLIT_REDIS_TLS` | `AUTO` | Redis over TLS (hiredis_ssl and OpenSSL): `ON`, `OFF`, or `AUTO` when OpenSSL is found |
| `SPLIT_FETCH_DEPENDENCIES` | `ON` | Download pinned dependencies that are not installed; `OFF` requires installed dependencies |
| `SPLIT_WARNINGS_AS_ERRORS` | `ON` | `-Werror` / `/WX` |
| `SPLIT_SANITIZER` | empty | `address` (with undefined behavior), `undefined` or `thread`; undefined-behavior findings terminate with failure |
| `SPLIT_CONFORMANCE_DIR` | empty (searched for) | The conformance suite; see [Testing](#conformance-and-shared-fixtures) |
| `SPLIT_REQUIRE_CONFORMANCE` | `OFF` | Fail the configure step when the conformance suite is not found (CI sets it) |
| `SPLIT_DART_FIXTURES_DIR` | empty (skipped) | The Dart SDK's shared evaluation fixtures; see [Testing](#conformance-and-shared-fixtures) |
| `SPLIT_PACKAGE_TEST_PREFIX` | empty | Registers the `split_package` test (below) installing into this prefix |

### Sample

[`examples/offline`](examples/offline) is a standalone project that evaluates flags from a local YAML file with the `localhost` key, so it needs no SDK key or network. It only uses `find_package`:

```sh
cmake -S examples/offline -B build-sample -DCMAKE_PREFIX_PATH=/opt/split-sdk
cmake --build build-sample
ctest --test-dir build-sample --output-on-failure
```

The `split_package` test does the whole round trip in fresh test-owned subdirectories under `SPLIT_PACKAGE_TEST_PREFIX` and the build directory. It installs the build three ways: everything at once, each product with a separate commons install (matching the separate commons and product release archives), and each product in its own prefix with commons in another. It checks that the other product is absent. Each install is consumed by configuring, building and, for the offline sample, running it with `find_package`. It also compiles the C++20 device sample against the installed package, but never runs that networked sample or sends analytics. Successful runs remove only those fresh subdirectories; existing parent files are left untouched. Failed runs retain their artifacts for diagnosis.

```sh
cmake -S . -B build -G Ninja -DCMAKE_BUILD_TYPE=Release -DSPLIT_PACKAGE_TEST_PREFIX=/tmp/split-prefix
cmake --build build --target split_commons split_server_side split_client_side
ctest --test-dir build -R split_package --output-on-failure
```

## Platforms

The ticket that asked for the SDK leaves the platforms open, so this is what has been checked, not a support commitment.

The historical results below cover the server SDK before device support. They are not device-mode test evidence. Full Linux device validation is deferred until implementation is integrated; a real RDK/EntOS device toolchain, hardware and resource budgets remain unverified.

| OS | Compiler | Checked |
|---|---|---|
| macOS arm64 | Apple clang 17 (Xcode 26 command line tools) | Current blocker fixes pass unit, OpenFeature, full conformance, shared dependency isolation and shared/provider installed-package checks. Fatal AddressSanitizer/UndefinedBehaviorSanitizer checks pass with the startup shim and leak detection disabled; six external Redis fixture cases skipped. Earlier static/provider package checks also passed |
| Linux arm64 (Ubuntu 24.04 container on Apple silicon) | GCC 13, Clang 18 | Current blocker fixes pass unit, OpenFeature, full conformance, shared dependency isolation, static/shared installed consumers and fatal AddressSanitizer/UndefinedBehaviorSanitizer checks, including required single-node/Sentinel/Cluster/TLS Redis fixtures. Comma-decimal locale subcheck skipped. Earlier Clang ThreadSanitizer audit passed; not rerun for these build-only fixes |
| Linux arm64 (`gcc:11` container on Apple silicon) | GCC 11, C++20 | Audited runtime source passes unit, OpenFeature and full conformance checks. Final isolation-test helpers also compile under C++17/20 |
| Linux x86_64 (Harness Cloud CI, Ubuntu 22.04 and 24.04) | GCC 11 and 13, Clang 18 | Unit, conformance, OpenFeature, installed-package checks, ASan + UBSan and ThreadSanitizer pass (runs #10 and #11 of the Harness pipeline `cpp_client_ci`, 17 November 2026) |
| Linux ARMv7 hard-float and AArch64, cross-built on x86_64, run under QEMU (Ubuntu 22.04 sysroot) | GCC 11.4 cross, C++20, device profile, `MinSizeRel` | Builds with warnings as errors; unit cases (except three fork cases qemu-user cannot run) and conformance pass; installed package consumed through `find_package`, also with static libstdc++ (Harness pipeline `cpp_client_rdk_dev`, run 8, 24 November 2026; not yet in `cpp_client_ci`). Emulation, not hardware: see `docs/building-for-devices.md` |
| Windows x86_64 | MSVC 2022 | Not built. `.github/workflows/ci.yml` describes a job, but it has never run and the Harness pipeline has no Windows stage |

The language is C++17; C++20 builds are checked with GCC 11. The build is CMake 3.24 or newer. The Harness pipeline `cpp_client_ci` runs automatically on pull-request creation, updates and reopening through the `cpp_client_pr` trigger, and can also be started manually. `.github/workflows/ci.yml` is the older GitHub definition and has never run.

The current conformance corpus contains 354 behavior cases and 310,423 hash-vector lines. Their combined total is not a count of distinct SDK feature scenarios. Redis integration coverage requires actual fixtures, not just a successful unit-test process without them.

Not targeted: Windows on ARM, musl, and compilers older than the ones above. Not checked: MIPS, 32-bit ARM soft-float, a libc older than glibc 2.34, and real RDK/EntOS hardware or sysroot (`docs/building-for-devices.md` has the details and the runtime symbol versions the cross-built program needs).

## Release gates

A release needs all of these on the release commit:

1. Every CI `test` job passes: unit tests and the full conformance suite with no skipped case files, under AddressSanitizer and UndefinedBehaviorSanitizer on Linux and macOS, ThreadSanitizer on Linux, C++17 and GCC 11 with C++20, and MSVC.
2. Every CI `package` job passes: static and shared installs on Linux and macOS, static on Windows, each installed whole and per product and consumed through `find_package` by `examples/offline` (server-side) and `examples/device` (client-side). Shared builds must also pass the dependency-symbol and mixed-process isolation checks.
3. The `versions/` file of each library being released (`commons`, `server_side`, `client_side`) holds the release version. Each library is versioned on its own, as in the Dart SDK; see `versions/README.md`.
4. The approved Apache 2.0 project licence is included in the repository and installed package, and distribution is approved separately.
5. Third-party notices are complete for the package being distributed. Bundled dependencies are installed and checked by `split_package`. Notices for system dependencies listed in `THIRD-PARTY.txt` must be supplied separately, and nobody has reviewed whether that set is complete.
6. Redis integration tests pass with required single-node, Sentinel, Cluster and TLS fixtures; missing fixtures must fail the required-fixture job rather than count as passes.
7. Confirm backend acceptance of the C++ SDK version and telemetry metadata, and validate the intended customer integration. Local mock-server and conformance results do not establish either.

## Requirements

- libcurl 7.68 or newer, with development headers (`libcurl4-openssl-dev` on Debian and Ubuntu; part of the macOS SDK). The system copy is used, so TLS follows the platform's libcurl. In-memory CA bundles and client certificates need libcurl 7.77.
- zlib with development headers (`zlib1g-dev` on Debian and Ubuntu; part of the macOS SDK), for compressed streaming notifications.
- nlohmann/json, PCRE2 and hiredis are used from the system when CMake finds them, otherwise downloaded at a pinned version and checked against a SHA-256. nlohmann/json is used only inside the library.
- OpenSSL, when found, for Redis TLS.
- On Windows, libcurl and zlib from a package manager such as vcpkg (`vcpkg install curl zlib`, then `-DCMAKE_TOOLCHAIN_FILE=<vcpkg>/scripts/buildsystems/vcpkg.cmake`).
- The conformance suite from `rust-client/conformance`, found next to the checkout or set with `-DSPLIT_CONFORMANCE_DIR=...` (see below).

## Build

```sh
cmake -S . -B build -G Ninja -DCMAKE_BUILD_TYPE=Debug
cmake --build build
ctest --test-dir build --output-on-failure
```

### Conformance and shared fixtures

The ~310k-case conformance suite lives in the `rust-client` repository (`rust-client/conformance`, about 18 MB) and is not copied into this one. The configure step looks for it in `-DSPLIT_CONFORMANCE_DIR`, the environment variable of the same name, `./conformance-suite` (a git-ignored checkout or link), and `rust-client/conformance` beside this checkout or beside any of its next three parent directories. It prints where it found it. If it finds nothing it prints a `WARNING` saying the conformance test is **skipped** and how to enable it; `-DSPLIT_REQUIRE_CONFORMANCE=ON` makes that an error.

Optionally, `-DSPLIT_DART_FIXTURES_DIR=<dart-client>/packages/e2e/test/shared_data` runs the Dart SDK's shared evaluation fixtures (split definitions, segments, expected treatments and impressions) against the client-side SDK, as `split_dart_fixtures` and, with the Dart-only JSON shapes rewritten to the wire format, `split_dart_fixtures_wire_format`. Without it the configure step says they are skipped. Differences that are understood are listed in `tests/shared_fixture_test.cpp` and printed, not failed; `SPLIT_DART_FIXTURES_STRICT=1` fails on them.

AddressSanitizer and UndefinedBehaviorSanitizer, which CI runs on Linux and macOS:

```sh
cmake -S . -B build -G Ninja -DCMAKE_BUILD_TYPE=Debug -DSPLIT_SANITIZER=address
cmake --build build
ctest --test-dir build --output-on-failure
```

`SPLIT_SANITIZER` also accepts `undefined` and `thread`. It is not supported with MSVC, so the Windows CI job runs without a sanitizer.

Apple's AddressSanitizer hangs at process startup on some macOS versions. For address-sanitized CTest runs, CMake loads the included dyld startup shim and disables unsupported macOS leak detection; native and conformance checks pass with that workaround. Linux retains leak detection. ThreadSanitizer crashes before `main` on the local macOS host, so its validation is on Linux, where containers need `--security-opt seccomp=unconfined`. The deliberate-overflow regression verifies that undefined-behavior findings fail even when runtime options request recovery.

## Layout

```
include/split/    public headers
src/core/         evaluation, matchers, hashing, validation, impressions (no I/O)
src/runtime/      HTTP over libcurl, storage, polling sync, delivery, telemetry, localhost
src/sdk/          the public client, factory and manager, and the events thread
tests/            the unit test binaries
conformance/      the conformance runner
cmake/            dependencies, the installed package config and the package test
examples/offline/ a standalone sample that consumes the installed package
examples/device/  a networked C++20 device sample; running it requires an approved test environment
```

## Licence

Licensed under the [Apache License, Version 2.0](LICENSE). The installed package includes the licence at `share/doc/split-sdk/LICENSE`. Third-party components retain their own licences; see `share/doc/split-sdk/third-party` and the release gates.
