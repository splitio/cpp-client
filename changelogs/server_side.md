# split-server-side

The server-side product: a server-side SDK key, any key evaluated, the key passed on every call. Localhost mode,
Redis and storage-wrapper consumer modes, segment definitions. Versioned in
`versions/server_side`; reports `cpp_mt-<version>` to the service. Requires `split-commons`.

## 0.3.1-beta

- Requires `split-commons` 0.3.1-beta. Soname remains `0.3`. No public API or ABI changes.
- Preserve Redis runtime behavior while fixing MSVC compilation for Winsock and hiredis headers.

## 0.3.0-beta

- Requires `split-commons` 0.3.0. Soname `0.3`. Logging for production: log level, structured log handler, runtime
  level changes and the `SPLIT_LOG_LEVEL` variable (see the commons changelog). No API changes in this product.

## 0.2.0 (beta)

- Requires `split-commons` 0.2.0. Soname `0.2`. `server_side::Config` is opaque, with setters (see the commons changelog). The
  public `split::RedisConfig` is gone: Redis is configured with `set_redis_host`, `set_redis_port`, `set_redis_url`,
  `set_redis_sentinels`, `set_redis_cluster_nodes` and the other `set_redis_*` setters (TLS, timeouts, pool, retries).
  Rebuild required.

## 0.1.0 (beta)

- No Harness Configs client: `ConfigsClient`, `GetConfig` and `GetAiConfig`, the `SPLIT_CONFIGS` build option and
  `split/server_side/configs.hpp` are gone. No other Split SDK has them (checked against the JavaScript browser SDK
  and the Dart SDK on 20 November 2026), so this SDK does not offer them either.
- Evaluation calls take `const Attributes&` and `const EvaluationOptions&`, both optional, after the key and flag. `Track` takes `const Properties&`, all optional. There are no pointer forms.
- Wire change in `Track`: an explicit empty properties map (`{}`) is now the same as passing none, so the event carries `"properties": null` where it used to carry `"properties": {}`. Likewise an empty attributes map reaches the impression listener as no attributes. Events with at least one property are unchanged.
- `split::server_side::SplitFactory`, `SplitClient` (key per call), `Config`.
- Headers in `split/server_side.hpp` and `split/server_side/` (`config.hpp`, `client.hpp`, `storage.hpp`).
- `Destroy()` on the server-side client destroys the whole factory (Dart's server-side client only flushes and closes
  itself). No signal handler is installed; call `Destroy()` from your own handler.
