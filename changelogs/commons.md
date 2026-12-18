# split-commons

The core both products share: evaluation, synchronization, streaming, impression and event recording, and the
factory machinery. Versioned in `versions/commons`. A product requires the commons version it was built with.

## 0.2.0 (unreleased)

- **Breaking change: rebuild and update your code.** `CommonConfig` and each product's `Config` are now opaque:
  they hold only a pointer to settings that live inside the library, and every option is a setter that returns the
  Config for chaining (`config.set_ready_timeout(5s).set_streaming_enabled(false)`). The public fields, and the
  public `ServiceUrls`, `ProxyConfig`, `TlsConfig`, `FallbackTreatment` and `FallbackTreatments` types, are gone. Replace
  `config.x = v;` with `config.set_x(v);`; nested settings are flattened (`set_split_proxy`, `set_sdk_url`...,
  `set_proxy`, `set_proxy_basic_auth`, `set_tls_ca_pem`, `set_tls_pinned_public_keys`, `set_fallback_treatment`,
  `set_flag_fallback_treatment`).
- Defaults live in the library. A Config that leaves an option alone gets the default of the library it runs
  with, so a later release can change a default without a rebuild. The default values are unchanged.
- Adding an option from now on is a new setter, so it no longer changes the size or layout of any public type, and
  the Config ABI can stay stable from 0.2.0 on.
- The soname changes from `0.1` to `0.2`, so an application linked against a 0.1.x shared library keeps loading
  0.1.x and is never silently run against 0.2.0. Static builds (the default) are not affected.
- `tools/check-abi.sh` compares each shared library with its last release tag (libabigail's `abidiff`, Linux) and fails
  when the ABI changes while the soname stays the same. It also fails when no release tag is reachable (a shallow
  clone without tags, for example), so it cannot pass without comparing; `--allow-missing` permits that before a
  library's first release.

## 0.1.0 (unreleased)

- First split from the single library: `split::commons` (headers `split/factory.hpp`, `config.hpp`, `types.hpp`,
  `version.hpp`), its own CMake package `split-commons`, Conan recipe and vcpkg port.
- Standalone release archives and `split-commons-v<version>` tags release commons without either product.
- `split::CommonConfig` holds the settings both products share; each product's `Config` extends it.
- `split::Factory` keeps only what both products have (`manager()`, readiness, consent, `status()`, `Destroy()`);
  `client()` belongs to the products.
- `SplitManager::Names()` lists the flag names, as `names` does in the Dart and JavaScript SDKs (the manager had
  `SplitNames()`; Go, Python and Ruby say `splitNames`).
