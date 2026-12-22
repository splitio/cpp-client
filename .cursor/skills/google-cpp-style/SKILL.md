---
name: google-cpp-style
description: Applies the Google C++ Style Guide (naming, headers, classes, ownership, comments) to the Harness FME C++ SDK, together with this repo's documented departures from it. Use when writing, reviewing or renaming C++ in this repo (src/, include/split/, tests/), when choosing a name for a type, function, enum value, constant or header guard, or when the user mentions the style guide, naming conventions or best practices.
---

# Google C++ Style for the FME C++ SDK

Source: <https://google.github.io/styleguide/cppguide.html>. The guide is the default. Where this repo
departs from it, the departure is listed under "Departures" and nowhere else. Formatting is mechanical
(`.clang-format`, `tools/format.sh`); do not hand-format.

## Naming

| Thing | Rule | Example |
|---|---|---|
| Types (class, struct, enum, alias, concept) | `PascalCase` | `SdkError`, `SyncContext` |
| Functions and methods | `PascalCase` | `BlockUntilReady()`, `GetTreatment()` |
| Trivial accessors and mutators | `snake_case`, named like the variable | `count()`, `set_count(int)` |
| Variables, parameters, struct fields | `snake_case` | `flush_timeout` |
| Private/protected class data members | `snake_case_` with trailing underscore | `runtime_` |
| Constants (`const`/`constexpr` with fixed value) | `kPascalCase` | `kDefaultConnectionTimeout` |
| Enumerators (scoped and unscoped) | `kPascalCase`, never `ALL_CAPS` | `RolloutPlanSource::kLocalFile` |
| Namespaces | `snake_case` | `split::runtime` |
| Macros (avoid defining them) | `SPLIT_UPPER_SNAKE` | `SPLIT_TEST` |
| Header guards | `SPLIT_<PATH>_<FILE>_<EXT>_` | `SPLIT_RUNTIME_RUNTIME_HPP_` |
| Files | lowercase, underscores | `segment_feed.cpp` |

- A function that is analogous to a standard-library entity may follow the standard's form (`begin`, `size`).
- Name things for what they mean in the domain (`membership`, `impression`, `treatment`), not how they are
  stored. Avoid abbreviations a new reader would not know; `id`, `url`, `ms` in a unit suffix are fine.
- Put the unit in the name when the type does not carry it: `timeout_ms`, or better a `std::chrono` type.

## Never rename by style alone

A rename is a mechanical commit with no behaviour change (see `CONTRIBUTING.md`, "Open-source workflow"). Style never
justifies changing any of these:

- Wire strings: JSON keys, HTTP paths and headers, query parameters, telemetry and `operationMode` values.
- Environment variables, file formats (`.split`, YAML), cache file names and the on-disk cache format.
- Names owned by another library: the OpenFeature C++ SDK interfaces the provider overrides, libcurl,
  hiredis, PCRE2, nlohmann/json, the standard library.
- `include/split` names without the public-API review in `CONTRIBUTING.md` ("Public API changes").

## Headers and includes

- Every header is self-contained and has a guard. No `#pragma once`.
- Include what you use; never rely on a transitive include. A `.cpp` includes its own header first, then
  C system, C++ standard, other libraries, then this project's headers, each group sorted.
- Forward-declare only when it avoids a real dependency; never forward-declare something from `std` or from
  another library.
- No `using namespace`. No unnamed namespace or `static` in a header. Definitions in headers are `inline`
  or templates and kept short.
- The layers in `ARCHITECTURE.md` decide who may include whom (`core` < `runtime` < `sdk` < `include/split`).

## Classes and functions

- Constructors do no virtual dispatch. Make single-argument constructors and conversion operators `explicit`.
- Declare copy and move explicitly: default them, delete them (types that own a thread, a socket or a lock),
  or write them. Use `= delete` over a private undefined declaration.
- Data members are private. A `struct` is only for passive data with public fields.
- Composition over inheritance. Inheritance is public, for an interface, with a virtual destructor, and
  `override` on every override. No multiple inheritance of implementations.
- Prefer returning values over output parameters. Inputs first, then outputs. Take cheap types by value,
  others by `const&`. An optional input is `std::optional` or `const T*`, never a magic value.
- Prefer small functions with one purpose (the repo limit is in `CONTRIBUTING.md`: 60 lines, complexity 15).
- Use `std::unique_ptr` for ownership, `std::shared_ptr` only for genuinely shared ownership, raw pointers
  and references for non-owning use. No `delete`; `new` only to call a private constructor from a factory.
- `const` and `constexpr` wherever they hold. `enum class` over plain `enum`. A small enum or type over a
  `bool` or magic string that carries meaning.
- No C-style casts; use `static_cast`. Avoid `reinterpret_cast`; it needs a comment saying why.
- Use `nullptr`, not `0` or `NULL`. Range-for and algorithms over index loops where clearer.
- Do not use `auto` where the type is not obvious from the right-hand side.
- Integers: use the fixed-width types for sizes on the wire (`std::int64_t`); `std::size_t` for sizes and
  counts. Do not use unsigned to mean "never negative".
- Use a lock via `std::lock_guard` or `std::unique_lock` only. No bare `lock()`/`unlock()`.

## Comments

- A comment says why, or states a contract: threading, ownership, what happens on failure. It does not
  repeat the code.
- A public header comment says what a caller needs: purpose, units, failure behaviour, thread-safety.
  No implementation history ("ported from ...") in a public header.
- Write `TODO(name): ...` with an owner. Do not leave commented-out code.

## Departures from the guide

Each is deliberate. Do not "fix" them toward the guide.

| Guide says | This repo does | Why |
|---|---|---|
| Do not use exceptions | Constructors and `block_until_ready` throw `SdkError`; internal code may throw; nothing else escapes the public API | A documented part of the API contract (`CONTRIBUTING.md`, "Public API changes"). Evaluation and tracking never throw. |
| 80-column lines, 2-space indent | 120 columns, 4 spaces | `.clang-format` |
| Files end in `.cc` and `.h` | `.cpp` and `.hpp` | Established extension; changing it is its own decision |
| Target the latest C++ standard | C++17 is the floor; CI also builds C++20 with GCC 11 | The device toolchain is GCC 11. Do not use a feature missing from the build's `CMAKE_CXX_STANDARD`. |

## Before you finish

```
tools/format.sh --check
tools/check-code-quality.sh
cmake --build build && ctest --test-dir build --output-on-failure
```

Warnings are errors (`-Wall -Wextra -Wpedantic -Werror`).

## Names kept in snake_case on purpose

The migration to the table above is complete. These stay snake_case, and a review should not flag them:

- Accessors named after a member or what they return (`status()`, `timeout()`, `manager()`, `device_key()`).
- Methods named after the type they return, such as `Snapshot snapshot()` and `client()`: PascalCase would
  make the name collide with the type inside its own class.
- `main`, `extern "C"` functions and global-namespace functions that mirror a C library.
- Overrides of names owned by another library (OpenFeature interfaces, libcurl callbacks).
- `SPLIT_TEST` test IDs and wire strings.

A free function whose natural name collides with a type gets a `Make` prefix (`MakeEvaluator`) or an
explicit name that says what it does.

## Public API names

`include/split` names changed once, before the first release (0.0.0). After a release, any rename there
follows the public-API review in `CONTRIBUTING.md`.
