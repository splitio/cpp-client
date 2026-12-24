# split-commons

The core both products share: evaluation, synchronization, streaming, impression and event recording, and the
factory machinery. Versioned in `versions/commons`. A product requires the commons version it was built with.

## 0.3.1-beta

- Preserve encoded dot segments in request paths so a device key cannot be normalized into a different route.
- Preserve behavior while fixing MSVC and Clang/libstdc++ compilation, environment access, and timed delivery waits.
- No public API or ABI changes. The soname remains `0.3`.

## 0.3.0-beta

- Logging for production. New in the public API: `Config::set_log_level` with `split::LogLevel` (`kNone` added after
  `kError`), `Config::set_log_handler` with `split::LogRecord` and `split::LogHandler` for structured logging, and
  `Factory::SetLogLevel` / `Factory::log_level()` to change the level of a running factory on every thread at once.
  The `SPLIT_LOG_LEVEL` environment variable (`debug`, `info`, `warn`, `error` or `none`) sets the level without a
  rebuild; `Factory::SetLogLevel` wins over both. These are additions: existing code builds unchanged.
- The default is still WARN and ERROR to stderr. Each line now has a UTC timestamp, the level, the factory
  (`split#N`), the thread id and the component that wrote it. The levels are defined (see the README's Logging
  section): ERROR when data or functionality is affected, WARN when the SDK is recovering, INFO for lifecycle and
  the effective configuration, DEBUG for each request and update.
- When INFO is hidden, the factory writes its environment (OS, CPU, compiler, standard library, libc, libcurl, TLS
  and zlib versions) and its configuration once, just before its first WARN or ERROR line.
- Privacy: the logs never contain the SDK key (only its last four characters), matching or bucketing keys, attribute
  or property values, header values, certificates, proxy credentials, the machine's host name, IP addresses or user
  name, or exception text from application callbacks. Custom service URLs show only scheme, host and port.
- A failed factory creation is logged once, as one ERROR with the reason, on every entry point; `SdkError::what()`
  carries the same reason.
- A handler or logger that throws never loses a line, ends the process or stops the SDK. Logging is safe in a child
  created by `fork()`.
- The soname changes from `0.2` to `0.3`. Rebuild to use 0.3.0; a binary linked against the 0.2 shared library keeps
  loading 0.2.x. Static builds (the default) are not affected.

## 0.2.0 (beta)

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

## 0.1.0 (beta)

- First split from the single library: `split::commons` (headers `split/factory.hpp`, `config.hpp`, `types.hpp`,
  `version.hpp`), its own CMake package `split-commons`, Conan recipe and vcpkg port.
- Standalone release archives and `split-commons-v<version>` tags release commons without either product.
- `split::CommonConfig` holds the settings both products share; each product's `Config` extends it.
- `split::Factory` keeps only what both products have (`manager()`, readiness, consent, `status()`, `Destroy()`);
  `client()` belongs to the products.
- `SplitManager::Names()` lists the flag names, as `names` does in the Dart and JavaScript SDKs (the manager had
  `SplitNames()`; Go, Python and Ruby say `splitNames`).
