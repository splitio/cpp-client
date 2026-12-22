# Architecture and source map

Read `ARCHITECTURE.md` for the full model and `docs/code-walkthrough.md` for the detailed request path.

## Layers and dependencies

Dependencies point downward only:

```text
include/split/   Public customer API
src/sdk/         Factory, client, manager, configuration, events glue
src/runtime/     I/O and threads: HTTP, sync, streaming, delivery, storage
src/core/        Pure deterministic logic: evaluation, hashing, parsing, validation
```

`src/core` must not gain runtime/sdk includes, threads, files, or network access. `tools/check-code-quality.sh` checks
layering and function size.

## Product boundaries

- `split_commons` contains `core`, `runtime`, and `sdk`.
- `split_server_side` adds localhost, Redis/storage consumers, and segment definitions.
- `split_client_side` adds per-key memberships, the key registry, persistent cache, and client flavor/edition.
- Product code must not leak into commons. Link-only checks verify that one product does not carry the other.
- Shared runtime differences belong in `runtime::Flavor`, not in `if (device_key)` branches.

For client-side work, readiness, memberships, events, and impressions are per served key. The first key and additional
keys must be covered separately where relevant. `factory.client(key)` adds a key; do not create another factory just to
serve another key.

## High-risk contracts

- Public headers are customer contracts. Signature/default/error/field-meaning changes need explicit API/ABI review.
- Evaluation and tracking do not throw across the public boundary. Constructors may throw; `TryCreate` is the value
  alternative.
- Every started thread is joined in `Stop()` or the destructor. Shutdown must flush pending impressions/events and be
  safe to call twice.
- `SplitSDKVersion` comes from the product's compiled version string. Client side is `cpp_st-<version>`; server side is
  `cpp_mt-<version>`. It appears in HTTP headers, telemetry, Redis metadata, and `ImpressionData::sdk_language_version`.
- Log and impression code must not expose secrets or customer targeting data.

## Where to look

| Task | Start here |
| --- | --- |
| Evaluation or matcher behavior | `src/core/evaluator.cpp`, `src/core/matcher.cpp`, `src/core/client.cpp` |
| Flag synchronization | `src/runtime/sync.cpp`, `src/runtime/api.cpp` |
| Streaming and notifications | `src/runtime/push.cpp`, `src/core/push.cpp` |
| Delivery, impressions, telemetry | `src/runtime/delivery.cpp`, `src/runtime/recorder.cpp`, `src/sdk/dispatcher.cpp` |
| Client-side keys and memberships | `src/client_side/key_registry.cpp`, `src/client_side/memberships.cpp`, `src/runtime/segment_feed.hpp`; server-side segment feeds are in `src/server_side/segment_definitions.cpp` |
| Configuration and lifecycle | `src/sdk/config.cpp`, `src/sdk/inner.cpp`, `src/sdk/factory.cpp` |
| Package/version metadata | `versions/`, `src/version.cpp`, `src/client_side/version.cpp`, `src/server_side/version.cpp`, `cmake/install.cmake` |
