# Questions for Comcast (draft)

Draft for the PM to send. Plain language on purpose. Each question says why we ask and what we will do with the
answer. The background is in [`docs/open-questions.md`](open-questions.md), question 1.

The SDK now has a Dart-style API: `split::client_side::SplitFactory` (one factory, a client for the device key, and
more clients for other keys on request) and `split::server_side::SplitFactory`. The earlier single-identity
`split::client::Client` wrapper is no longer public: there is one way to do each thing.

## 1. Do you need several identities (the device key plus others) in one process?

**Why we ask:** the factory can serve extra keys (`factory.client(key)`, up to 100) with their own readiness and
events, and that has a cost in code, tests and streaming reconnects. If one device is one identity, the extra keys are
not needed.

**What we do:**
- *Yes:* keep `factory.client(key)`, and ask how many keys and how often they change (it decides the key limit and
  whether the streaming token renewal on each change is acceptable). Ask also whether their other identities should
  survive a restart, since only the first key is stored in the device cache today.
- *No, one identity per device:* tell them to use the first key only; keep the feature (it matches the other client
  SDKs) but do not tune or qualify it for their release.

## 2. Do you build with C++ exceptions enabled?

**Why we ask:** the constructors throw `split::SdkError` for a bad key or configuration, and the server-side `BlockUntilReady` throws on
timeout. `Create` and `TryCreate` never throw, so they matter only if exceptions are off or if you do not want a throw
at start-up.

**What we do:**
- *Exceptions on:* either style works; recommend `Create` (the application starts whatever happens) or `TryCreate` (you
  want the reason), and `BlockUntilReady` (it throws `SdkError(kTimeout)` on a timeout).
- *Exceptions off (`-fno-exceptions`):* the public headers compile that way and `Create` and `TryCreate` do not
  throw (there is no non-throwing blocking wait: poll `IsReady()` or use the `kSdkReady` event), but the library
  itself is built with exceptions. Ask whether they build the SDK from
  source or link our binary. If they need a library built without exceptions, that is a separate piece of work to
  scope, not something we claim today.
- *Don't know:* assume exceptions are on, and recommend `Create`.
