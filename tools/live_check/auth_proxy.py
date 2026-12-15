#!/usr/bin/env python3
"""An HTTP CONNECT proxy that wants credentials, to test the SDK's proxy authentication against the real service.
TLS is end to end: the proxy only carries bytes after it has checked the Proxy-Authorization header.

    auth_proxy.py PORT basic:USER:PASSWORD
    auth_proxy.py PORT bearer:TOKEN

A request without the right header gets 407 and nothing is tunnelled. Every decision is printed (never the credentials).
"""
import asyncio
import base64
import sys
import time

START = time.monotonic()
COUNTS = {"accepted": 0, "rejected": 0}


def say(text):
    print(f"[{time.monotonic() - START:7.1f} s] {text}", flush=True)


async def pipe(reader, writer):
    try:
        while data := await reader.read(65536):
            writer.write(data)
            await writer.drain()
    except (ConnectionError, OSError, asyncio.CancelledError):
        pass
    finally:
        try:
            writer.close()
        except OSError:
            pass


def make_handler(expected):
    async def handle(reader, writer):
        try:
            head = await reader.readuntil(b"\r\n\r\n")
            lines = head.decode("latin-1").split("\r\n")
            target = lines[0].split()[1]
            headers = {k.lower(): v for k, v in (l.split(": ", 1) for l in lines[1:] if ": " in l)}
            if headers.get("proxy-authorization") != expected:
                COUNTS["rejected"] += 1
                say(f"407 for CONNECT {target} (rejected so far: {COUNTS['rejected']})")
                writer.write(b"HTTP/1.1 407 Proxy Authentication Required\r\n"
                             b"Proxy-Authenticate: Basic realm=\"live-check\"\r\nContent-Length: 0\r\n\r\n")
                await writer.drain()
                writer.close()
                return
            host, _, port = target.rpartition(":")
            upstream_reader, upstream_writer = await asyncio.open_connection(host, int(port))
            COUNTS["accepted"] += 1
            say(f"200 for CONNECT {target} (accepted so far: {COUNTS['accepted']})")
            writer.write(b"HTTP/1.1 200 Connection Established\r\n\r\n")
            await writer.drain()
            await asyncio.gather(pipe(reader, upstream_writer), pipe(upstream_reader, writer))
        except (asyncio.IncompleteReadError, ConnectionError, OSError):
            pass
        finally:
            try:
                writer.close()
            except OSError:
                pass

    return handle


async def main(port, spec):
    kind, _, rest = spec.partition(":")
    if kind == "basic":
        user, _, password = rest.partition(":")
        expected = "Basic " + base64.b64encode(f"{user}:{password}".encode()).decode()
    elif kind == "bearer":
        expected = "Bearer " + rest
    else:
        sys.exit("spec must be basic:USER:PASSWORD or bearer:TOKEN")
    server = await asyncio.start_server(make_handler(expected), "127.0.0.1", port)
    say(f"proxy listening on 127.0.0.1:{port} ({kind})")
    async with server:
        await server.serve_forever()


if __name__ == "__main__":
    asyncio.run(main(int(sys.argv[1]), sys.argv[2]))
