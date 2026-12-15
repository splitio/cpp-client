# split-client-side

The client-side product: a client-side SDK key, a client bound to one key, several keys on one factory, per-key
readiness and events, persistent cache. Versioned in `versions/client_side`; reports `cpp_st-<version>` to the
service. Requires `split-commons`.

## 0.0.0 (unreleased)

- `split::client_side::SplitFactory` (`client()`, `client(key)`), `SplitClient` (bound to its key), `Config`.
- Headers in `split/client_side.hpp` and `split/client_side/config.hpp`.
- `Create` never throws; an invalid key gives a client that does nothing.
