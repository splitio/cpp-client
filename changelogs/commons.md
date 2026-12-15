# split-commons

The core both products share: evaluation, synchronization, streaming, impression and event recording, and the
factory machinery. Versioned in `versions/commons`. A product requires the commons version it was built with.

## 0.1.0 (unreleased)

- `EvaluationTarget` adds an optional product-owned rebinding hook for OpenFeature context changes.

- First split from the single library: `split::commons` (headers `split/factory.hpp`, `config.hpp`, `types.hpp`,
  `version.hpp`), its own CMake package `split-commons`, Conan recipe and vcpkg port.
- Standalone release archives and `split-commons-v<version>` tags release commons without either product.
- `split::CommonConfig` holds the settings both products share; each product's `Config` extends it.
- `split::Factory` keeps only what both products have (`manager()`, readiness, consent, `status()`, `Destroy()`);
  `client()` belongs to the products.
- `SplitManager::Names()` lists the flag names, as `names` does in the Dart and JavaScript SDKs (the manager had
  `SplitNames()`; Go, Python and Ruby say `splitNames`).
- `split::EvaluationTarget` lets an external adapter take a factory of either product.
