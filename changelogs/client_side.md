# split-client-side

The client-side product: a client-side SDK key, a client bound to one key, several keys on one factory, per-key
readiness and events, persistent cache. Versioned in `versions/client_side`; reports `cpp_st-<version>` to the
service. Requires `split-commons`.

## 0.1.0 (unreleased)

- `EvaluationTarget` supports product-owned client rebinding for OpenFeature context changes. The default adapter target preserves direct `factory.client()` behavior; rebound keys remain registered until factory shutdown, matching the Dart provider.

- Evaluation calls (`GetTreatment`, `GetTreatments`, the `WithConfig` and flag-set variants) take `const Attributes&` and `const EvaluationOptions&`, both optional. `Track` takes `const Properties&`, also optional. There are no pointer forms: pass attributes inline, as a variable, or leave them out.
- Wire change in `Track`: an explicit empty properties map (`{}`) is now the same as passing none, so the event carries `"properties": null` where it used to carry `"properties": {}`. Likewise an empty attributes map reaches the impression listener as no attributes. Events with at least one property are unchanged.
- `split::client_side::SplitFactory` (`client()`, `client(key)`), `SplitClient` (bound to its key), `Config`.
- Headers in `split/client_side.hpp` and `split/client_side/config.hpp`.
- `Create` never throws; an invalid key gives a client that does nothing.
- `SplitClient::BlockUntilReady(timeout)` waits for the client's own key and throws `SdkError(kTimeout)` on a
  timeout (`kStart` for a client that could not be created, a destroyed factory or a key no longer served), as the
  Go and Ruby clients do. There is no non-throwing `WaitUntilReady`: no other SDK has one. A host without
  exceptions polls `IsReady()` or waits for `kSdkReady`.
