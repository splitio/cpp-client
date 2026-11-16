# split-server-side

The server-side product: a server-side SDK key, any key evaluated, the key passed on every call. Localhost mode,
Redis and storage-wrapper consumer modes, segment definitions, the Configs client. Versioned in
`versions/server_side`; reports `cpp_mt-<version>` to the service. Requires `split-commons`.

## 0.0.0 (unreleased)

- `split::server_side::SplitFactory`, `SplitClient` (key per call), `Config`.
- Headers in `split/server_side.hpp` and `split/server_side/` (`config.hpp`, `client.hpp`, `storage.hpp`,
  `configs.hpp`).
- `Destroy()` on the server-side client destroys the whole factory (Dart's server-side client only flushes and closes
  itself). No signal handler is installed; call `Destroy()` from your own handler.
