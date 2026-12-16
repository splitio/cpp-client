# Public API review: client side

Review of 18 November 2026, as `CONTRIBUTING.md` asks before a first release ("Public API changes"). It covers the
headers a client-side customer includes: `split/client_side.hpp`, `split/client_side/config.hpp`, `split/factory.hpp`,
`split/config.hpp`, `split/types.hpp`, `split/version.hpp`. The server-side headers (`server_side*.hpp`,
`server_side/*.hpp`) and `openfeature.hpp` were not reviewed. This is a read of the headers, not a measurement: nothing
here was compiled or run for it.

Two kinds of finding. **Fix before the headers are frozen** changes a signature, a default or a name, which is
cheap now and a major version later. **Comment or doc fix** changes no behaviour.

## What is good and should stay

- One shape for both products, close to Dart: `SplitFactory::Create(sdk_key, key, config)`, `factory.client()`,
  `factory.client(key)`, `client.GetTreatment(flag)`, `Track`, `On`, `Destroy`.
- Nothing throws after creation. `Create` never throws and `TryCreate` returns the reason by value, so a host built
  without exceptions can use the SDK (the headers compile with `-fno-exceptions`).
- Durations are `std::chrono`, so a unit mistake is a compile error.
- `Config` is a plain struct with defaults, so a field can be added in a minor release without breaking callers.
- Handles (`Factory`, `SplitClient`, `SplitManager`) are cheap to copy and share the SDK, and the lifetime and
  callback-cycle rules are written down.
- Every behavioural difference from Dart, JavaScript and the mobile SDKs is written next to the thing it affects.

## Fix before the headers are frozen

1. **`[[nodiscard]]` is missing everywhere.** Nothing in the headers is marked, so `SplitFactory::TryCreate(...)`,
   `client.IsReady()`, `client.Track(...)` and `client.Flush(...)` can have their result dropped without a
   warning. The dangerous ones are `TryCreate` (the error is lost) and `Flush` (a timeout is lost). Add it to
   those, to `IsReady` and `Track`, and to `Create`. (`WaitUntilReady`, which was in this list, was removed.) This is source-compatible except for callers
   built with `-Werror`.
2. **`SdkError::Kind` and `EvaluationError` can grow, and a `switch` over either will then break.** `kStart`
   already stands for several causes. During the `0.x` releases, adding an enumerator is a compatible change.
   Consumers must keep a `default:` branch in switches over these enums so a new enumerator does not fail
   `-Wswitch -Werror` builds.
3. **Three overloads on each of the nine evaluation calls.** *(Done 19 November 2026, see the decision log: now one function per call; `GetTreatmentDetails` is private, so eight calls.)* Each `GetTreatment*` takes `const Attributes*`
   (nullable), and also `const Attributes&` with `options` as a pointer or as a reference: 27 overloads to freeze and
   document. Calls such as `GetTreatment("f", {})`, `GetTreatment("f", {{"plan", "pro"}})` and
   `GetTreatment("f", nullptr)` all compile (checked with GCC syntax-only), but which overload a bare `{}` picks is a
   rule most readers do not know. Decide now whether to keep the pointer forms or keep only the reference forms plus
   a call without attributes. Dropping a form later is a break.
4. **`Status::last_segments_sync_ms` is named for server-side segments.** On a client-side factory it holds the
   memberships sync time. Rename to a neutral name (for example `last_segments_or_memberships_sync_ms`) or document
   it in `Status`. Renaming later is a break.
5. **`CommonConfig::events_first_push_window` and `events_push_rate` interact** (the window only counts when shorter
   than the period; the default 0 disables it) and `impressions_refresh_rate` has silent minimums (1 s and 60 s).
   A value below a minimum is clamped or rejected depending on the field. List in one place which fields clamp, which
   are rejected and which are logged, so the behaviour is part of the contract. (Documentation, but it fixes a
   behaviour.)

## Comment or doc fix (no behaviour change)

6. `types.hpp` (`SdkError::Kind`, kStart): "such as an invalid device_key" refers to a field that no longer exists;
   it is the `Key` now.
7. `config.hpp`, header comment ("One struct for both flavors"): out of date. `client_side::Config` and
   `server_side::Config` are separate types over `CommonConfig`, and a `client_side::Config` has no `redis`,
   `storage_wrapper` or localhost key to refuse, so "a client_side::SplitFactory refuses the server-only ones" cannot
   happen. Rewrite it.
8. `factory.hpp` line 34 names `Config::redis` and `Config::storage_wrapper`; they are `server_side::Config` members.
9. `CommonConfig::flush_timeout` says "`destroy`"; the method is `Destroy()`.
10. `client_side.hpp` says the first key is the one persisted to the cache and reported by `Factory::IsReady()`, and
    `SplitClient::IsReady()` says cache-served data does not make it true. Put those two facts in one sentence at the
    top of `Config::DeviceCacheConfig`, where a customer sets it up.

## Questions that need an owner, not a code change

- **ABI.** Patch releases preserve API and ABI compatibility. A `0.x` minor release may change the API or ABI and
  changes the soname; from `1.0.0`, minor and patch releases preserve compatibility within the major soname. A shared
  library shipped as a system `.so` must be consumed under that rule (stated in `config.hpp` and `versions/README.md`).
- **Exceptions.** Whether Comcast builds with exceptions is still unanswered (`docs/comcast-questions.md`); the
  constructors and the server-side `BlockUntilReady` throw by design.
- **Version string.** `versions/client_side` is `0.1.0`, so the service sees `cpp_st-0.1.0`. The backend must accept
  the new language tag (release gate 8 in the README).
- **Semver for `Config`.** Callers must set fields by name rather than positional aggregate initialization. A new
  defaulted field preserves existing source behavior but changes struct size and layout, so it is an ABI break: bump
  the minor version before `1.0.0` and the major version from `1.0.0` onward.

## Decision log

| # | Decision | Owner | State |
|---|---|---|---|
| 1 | Add `[[nodiscard]]` | maintainer | open |
| 2 | `SdkError::Kind` and `EvaluationError` are extensible during `0.x`; consumers must keep a `default:` branch | maintainer | done, Dec 2026 |
| 3 | Drop the pointer overloads: each of the 8 evaluation calls is one function taking `const Attributes&` and `const EvaluationOptions&`, both defaulted to empty (an empty value means none). Client-side and server-side headers, 24 overloads became 8. The same rule applies to `Track` (`const Properties&`). The private `GetTreatmentDetails` keeps its pointers. Decided on the merits for any customer, not on Comcast's call sites: nothing is released, so nobody depends on the pointer forms | maintainer | done, 19 Nov 2026 (local branch, not pushed) |
| 4 | Rename `last_segments_sync_ms` | maintainer | open |
| 5 | Clamp / reject / log table for config fields | maintainer | open |
| 6-9 | Comment fixes (also the same stale "redis / storage_wrapper" wording in `client_side.hpp`) | anyone | done, 18 Nov 2026 |
| 10 | One sentence on the cache key at `DeviceCacheConfig` | anyone | open |
| 11 | `GetTreatmentDetails` (no other Split SDK has it; manager review B11) made private; the OpenFeature adapter, tests and `live_check` use `detail::DetailsAccess` | maintainer | done, 18 Nov 2026 |
| 12 | No adapter extension point: `EvaluationTarget` / `MakeEvaluationTarget` are not part of the public API. Adapters such as the OpenFeature providers use `GetTreatmentWithConfig` and the other public calls, as the Dart and JavaScript providers do. `GetTreatmentDetails` and `detail::DetailsAccess` stay private/internal | maintainer | decided, Dec 2026 (supersedes FME-22723's extension-point plan) |
