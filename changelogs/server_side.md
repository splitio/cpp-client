# split-server-side

The server-side product: a server-side SDK key, any key evaluated, the key passed on every call. Localhost mode,
Redis and storage-wrapper consumer modes, segment definitions, the Configs client. Versioned in
`versions/server_side`; reports `cpp_mt-<version>` to the service. Requires `split-commons`.

## 0.0.0 (unreleased)

- Evaluation calls take `const Attributes&` and `const EvaluationOptions&`, both optional, after the key and flag. `Track` takes `const Properties&` and `ConfigsClient::GetConfig`/`GetAiConfig` take the same two references, all optional. There are no pointer forms.
- Wire change in `Track`: an explicit empty properties map (`{}`) is now the same as passing none, so the event carries `"properties": null` where it used to carry `"properties": {}`. Likewise an empty attributes map reaches the impression listener as no attributes. Events with at least one property are unchanged.
- `split::server_side::SplitFactory`, `SplitClient` (key per call), `Config`.
- Headers in `split/server_side.hpp` and `split/server_side/` (`config.hpp`, `client.hpp`, `storage.hpp`,
  `configs.hpp`).
- `Destroy()` on the server-side client destroys the whole factory (Dart's server-side client only flushes and closes
  itself). No signal handler is installed; call `Destroy()` from your own handler.
