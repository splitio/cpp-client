# Contributing

Read `ARCHITECTURE.md` first. This file is the checklist for a change.

## Build and test

```
cmake -S . -B build -G Ninja -DCMAKE_BUILD_TYPE=Debug
cmake --build build
ctest --test-dir build --output-on-failure
```

Useful variants: `-DSPLIT_SANITIZER=address|undefined|thread`, `-DSPLIT_OPENFEATURE=ON`,
`-DSPLIT_DEVICE_PROFILE=ON`. The conformance suite is found at `../rust-client/conformance` or through
`-DSPLIT_CONFORMANCE_DIR`.

## Before you commit

```
tools/format.sh                 # clang-format; use --check to only report
tools/check-code-quality.sh     # layering and function size; needs `pip install lizard`
ctest --test-dir build          # unit tests and the conformance suite
```

CI runs the same tests on the compiler and sanitizer matrix in `.github/workflows/ci.yml`. Warnings are
errors (`-Wall -Wextra -Wpedantic -Werror`). To try a Linux compiler locally, run
`tools/docker-check.sh ubuntu:22.04 20 address` (GCC 11, C++20) or
`tools/docker-check.sh ubuntu:24.04 17 thread clang` (needs a running Docker daemon, for example Colima).

## Code rules

Structure
- **Respect the layers.** `core` is pure, `runtime` does I/O, `sdk` glues, `include/split` is the API. The
  check script fails on an upward include.
- **Functions: at most 60 lines of code and cyclomatic complexity 15.** Split by extracting a named
  function, not by adding a comment. `tools/code-quality-baseline.txt` lists functions that were already
  over the limit; it may only shrink. Lowering it is welcome; adding to it needs a reason in the review.
- **Files: aim for under 500 lines**, and one cohesive responsibility. A file that needs a section
  comment to say "now we do something else" should be two files.
- **One flavour seam.** Shared runtime code never tests `device_key`. Add a member to `Flavor` instead (see "The flavour seam" in `ARCHITECTURE.md`).

Readability
- Name things for what they mean in the domain (`membership`, `impression`, `treatment`), not for how they
  are stored.
- A comment says why, or states a contract (threading, ownership, what happens on failure). It does not
  repeat the code.
- Comments in headers describe the contract a caller needs. Keep implementation history ("ported from
  `x.rs`") out of public headers.
- Prefer a small type or enum over a bool or a magic string that carries meaning.

Safety
- **RAII everywhere.** No `delete`, and `new` only to call a private constructor from a factory function. Lock
  with `std::lock_guard` or `std::unique_lock`, never bare `lock()`/`unlock()` calls on a mutex.
- **Threads:** every thread a component starts is joined in its destructor or `Stop()`, and `Stop()` is
  safe to call twice and from any thread. A new thread needs a test that starts and stops it.
- **No exception escapes the public API** except constructors (and `BlockUntilReady`). `TryCreate` is the non-throwing way
  to construct, and shares its conversion (`src/sdk/try_create.hpp`) with every factory. Internal code may throw; the boundary
  catches it and logs.
- **Never log or store a secret** (SDK key, credentials). Log lines mask the SDK key (`MaskKey`); use it.

## Tests

- Every behaviour change has a test in the same commit. A bug fix starts with a test that fails.
- Evaluation, hashing and validation behaviour must keep passing the shared conformance suite. If a
  conformance case seems wrong, raise it; do not edit it to pass.
- Network behaviour is tested against `tests/mock_server.cpp`, not against mocks of our own classes.
- Tests are deterministic: no fixed sleeps to wait for another thread; wait on a condition with a timeout.

## Public API changes

The headers in `include/split` are a contract with every customer. A change to a signature, a default, an
error kind, or the meaning of a field needs an explicit review and a version bump
following semver, with the change written up in the release notes. Adding an optional field with a safe default is fine; changing what an existing one does
is not.

## Dependencies

A new third-party dependency, or a change to a pinned version in `cmake/dependencies.cmake`, needs
approval before it is added. State the package, why a few lines of our own code would not do, its licence
and the platforms it builds on.

## Commits

One logical change per commit, and a message that says why. Keep mechanical changes (formatting, renames,
moves) in their own commit, with no behaviour change, so a reviewer can skip them.
