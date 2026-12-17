# Security review: client side, first pass

Review of 18 November 2026. This is a **manual read** of three areas, done by one reviewer (an AI assistant working with
the maintainer), not an independent security review. An automated review of the whole branch diff was attempted and could
not compute the diff. Nothing was fuzzed or exploited for this; every finding below comes from reading the code and,
where it says so, from a libcurl behaviour I know and did not re-test here. A real security review of the whole
SDK by someone else is still open (risk 10 in `docs/risk-strategy.md`).

## Read

- `src/runtime/http.cpp`: every HTTPS request, TLS options, redirects, proxy, headers, response limits, log scrubbing.
- `src/client_side/cache.cpp`: the device cache file.
- Size limits only, by search, in `src/runtime/push.cpp` and `src/core/push.cpp` (streaming line, event and decompression
  caps).

## Not read

The evaluator, the regular-expression and hashing code, `src/core/json.cpp`, threading and fork handling, the Redis
consumer, OpenFeature, the build and the dependency pins, the live-check and soak tools, and the examples.

## What holds up

- Certificate and host verification are libcurl's defaults: no `CURLOPT_SSL_VERIFYPEER` or `VERIFYHOST` override exists in
  the source.
- Custom CA replaces the default trust (the compiled-in file and directory are cleared), and Secure Transport, which would
  ignore it, is refused. A pin that the backend cannot apply fails the request instead of being skipped, and a pin
  entry that is unusable (an empty list, an empty pin, or a pin containing `;`) is rejected when the factory is created.
  Host patterns ignore case and one trailing dot, so `sdk.split.io.` is pinned like `sdk.split.io`.
- Redirects are limited to http and https, and never leave https once a request started there.
- Base URLs reject embedded credentials, query strings, fragments and control characters. Header names and values reject
  CR, LF and NUL, including from the header hook and the proxy token. Hook headers cannot replace the SDK's own.
- The SDK key is sent only in `Authorization`. Log lines and error text mask it and redact query strings.
- The response size cap counts decoded bytes (libcurl decodes before the write callback), so a compressed bomb on a REST
  call is capped; streaming payload inflation is capped at 16 MB and a streaming event at 32 MB.
- The cache never holds the SDK key, the key, impressions or events (per its header), checks a format version, a
  fingerprint of its identity, an expiry, and a 64 MB size limit, and ignores a file that does not parse.

## Findings

Severity is my judgement for a device SDK, from 1 (fix before a customer build) to 3 (hardening).

| # | Sev | Where | Finding | Suggested fix |
|---|---|---|---|---|
| S1 | 2 | `http.cpp` `Perform` | No minimum TLS version is set. libcurl's default minimum is TLS 1.0 unless the TLS library or the system policy is stricter (not re-tested here); a device image with an old policy would accept it. | `CURLOPT_SSLVERSION` = `CURL_SSLVERSION_TLSv1_2` (libcurl 7.54+ for the form with a minimum); test with a TLS 1.1-only server in the mock. |
| S2 | 2 | `http.cpp` `Perform`, `ApplyTls` | `CURLOPT_FOLLOWLOCATION` is on (up to 10 redirects). libcurl drops the `Authorization` header on a redirect to another host (since 7.58, not re-tested here) but still sends the other SDK headers (`SplitSDKClientKey`, the machine headers on server side, hook headers), and the pins are chosen for the first URL only, so a redirect from an unpinned host to a pinned one is not pinned. | Turn redirects off unless the service is known to redirect, or follow them only within the same host and re-apply pins per hop. |
| S3 | 2 | `cache.cpp` `WriteLocked` | The temporary file `<cache>.tmp` is opened with `std::ofstream` (default permissions, follows symlinks) and only then `chmod` to 0600. In a directory others can write to, the file is briefly readable and a planted symlink at that name is truncated and overwritten. The header says the directory must be private, which limits this. | Create it with `open(O_WRONLY|O_CREAT|O_EXCL|O_NOFOLLOW, 0600)`, write, `fsync`, then `rename`. |
| S4 | 3 | `cache.cpp` `WriteLocked` | No `fsync` before `rename`. A set-top box loses power often; on some file systems that can leave an empty cache file after a power cut. The loader ignores it, so the cost is a slower first start, not wrong data. | `fsync` the file (and the directory) before the rename. |
| S5 | 3 | `http.cpp` `Perform` | Non-streaming requests have no overall timeout; only "slower than 1 byte per second for N seconds" (`LOW_SPEED_*`). A server that sends a byte or two a second holds the sync thread until `Destroy()` aborts it. | `CURLOPT_TIMEOUT_MS` for REST requests (for example 60 s), keeping the flush deadline override. |
| S6 | 3 | `config.hpp`, `push.cpp` | The 8 MB response cap is a client-side default only; server-side leaves it unlimited unless set. Streaming allows a 32 MB line buffer and a 16 MB inflated payload, which is a lot for a small device. | Document the numbers; consider a smaller streaming cap on device builds. |
| S7 | 3 | `cache.cpp` | The cache is not authenticated: whoever can write the file can change the flag rules the device evaluates before the first sync completes. The file name carries a non-cryptographic 64-bit FNV-1a hash of the SDK key, the key and the filter, which exposes nothing practical. | State it in the header and the docs next to "private directory"; optionally write with owner-only directory permissions (0700) when the SDK creates it. |
| S8 | 3 | `cache.cpp` `Load` | A 64 MB file is read whole and parsed, which can take several times that in memory on a small device; the check and the read are separate (the file can change between them). | Lower the cap to a small multiple of `device_max_response_bytes`; read with the size from the open handle. |
| S9 | 3 | `http.cpp` | The reserved-header list does not include `Host`, `Cookie`, `Proxy-Authorization`, `Content-Length` or `Transfer-Encoding`. The header hook is the application's own code, so this is hardening only. | Add them to `kReservedHeaders`. |

None of these is a remotely exploitable memory error that I found. S1 to S3 are the ones I would fix before a customer
build because each is a small change and closes a way a network or local attacker could affect a device.

## Next

1. Fix S1 to S3 with tests (a TLS 1.1 server in `tests/mock_server.cpp`; a redirect test; a symlink and permissions test
   for the cache).
2. Get a review of the areas not read, by someone who did not write the code, with the fuzz targets and the conformance
   corpus at hand.
3. Add `SECURITY.md` with where to report and the response time, before the repository is opened.
