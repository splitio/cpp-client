# split-client-side

The client-side product: a client-side SDK key, a client bound to one key, several keys on one factory, per-key
readiness and events, persistent cache. Versioned in `versions/client_side`; reports `cpp_st-<version>` to the
service. Requires `split-commons`.

## 0.3.1-beta

- Requires `split-commons` 0.3.1-beta. Soname remains `0.3`. No public API or ABI changes.
- Cache loading now warns when a non-directory ancestor blocks the configured path or a filesystem probe fails.
  An ordinarily absent cache hierarchy remains silent, and cache behavior is otherwise unchanged.

## 0.3.0-beta

- Requires `split-commons` 0.3.0. Soname `0.3`. Logging for production: log level, structured log handler, runtime
  level changes and the `SPLIT_LOG_LEVEL` variable (see the commons changelog). No API changes in this product.

## 0.2.0 (beta)

- Requires `split-commons` 0.2.0. Soname `0.2`. `client_side::Config` is opaque, with setters (see the commons changelog). The
  device options are `set_device_cache_directory` (turns the persistent cache on), `set_device_cache_expiration`,
  `set_device_cache_clear_on_init`, `set_device_cache_prefix` and `set_device_max_response_bytes`;
  `Config::DeviceCacheConfig` is gone. Rebuild required.

## 0.1.0 (beta)

- Evaluation calls (`GetTreatment`, `GetTreatments`, the `WithConfig` and flag-set variants) take `const Attributes&` and `const EvaluationOptions&`, both optional. `Track` takes `const Properties&`, also optional. There are no pointer forms: pass attributes inline, as a variable, or leave them out.
- Wire change in `Track`: an explicit empty properties map (`{}`) is now the same as passing none, so the event carries `"properties": null` where it used to carry `"properties": {}`. Likewise an empty attributes map reaches the impression listener as no attributes. Events with at least one property are unchanged.
- `split::client_side::SplitFactory` (`client()`, `client(key)`), `SplitClient` (bound to its key), `Config`.
- Headers in `split/client_side.hpp` and `split/client_side/config.hpp`.
- `Create` never throws; an invalid key gives a client that does nothing.
- No limit on the number of keys a factory serves, as in the Dart and JavaScript client SDKs. The 100-key cap
  (where `client(key)` for the 101st key returned a client that did nothing) is removed.
- No blocking wait: like the Dart and JavaScript client SDKs, the client-side SDK is asynchronous. Wait with
  `On(kSdkReady)` / `On(kSdkReadyTimedOut)` (`Config::ready_timeout`) or poll `IsReady()`. `SplitClient::BlockUntilReady`,
  `Factory::BlockUntilReady` on a client-side factory and `SplitManager::BlockUntilReady` do not exist; `BlockUntilReady`
  stays on `server_side::SplitFactory` (Go, Java, Python and Ruby have it).
