# Claude Code guidance for cpp-client

Start with `.claude/README.md`, then read only the specifications relevant to the task. The human contribution guide is
`CONTRIBUTING.md`; the detailed architecture is `ARCHITECTURE.md`.

## Non-negotiables

- Keep `src/core` pure, `src/runtime` responsible for I/O and threads, `src/sdk` for glue, and `include/split` for the
  public API. Shared runtime code asks `Flavor`; it does not branch on `device_key`.
- Every behavior change needs a deterministic test. Use `tests/mock_server.cpp` for HTTP behavior and loopback fixtures
  for Redis. Do not require a live SDK key for normal tests.
- Never read, print, commit, or send SDK keys, tokens, customer data, or credentials to an external service. Do not
  create credentials or change secret settings.
- Do not commit, push, merge, move/delete tags, publish packages, edit Jira/Confluence, or run a publishing pipeline
  without the user's explicit approval for that action. Never push directly to `main` or bypass review rules.
- Keep build and package metadata consistent: `versions/`, compiled SDK identity, CMake config versions, vcpkg/Conan
  manifests, tags, registry REF/SHA512, and documentation baselines.

## Fast commands

```sh
cmake -S . -B build -G Ninja -DCMAKE_BUILD_TYPE=Debug -DSPLIT_WARNINGS_AS_ERRORS=ON
cmake --build build --parallel
ctest --test-dir build --output-on-failure --no-tests=error
tools/format.sh --check
tools/check-code-quality.sh
```

Before finishing, run the change-specific checks in `.claude/specs/testing.md` and report exactly what passed and what
was not run. Do not claim full conformance when its fixture suite was skipped.
