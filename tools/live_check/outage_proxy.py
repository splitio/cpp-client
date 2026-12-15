#!/usr/bin/env python3
"""An HTTP CONNECT proxy whose behaviour follows a timetable, to cut and restore the network path between the SDK and
the real service without touching the service. TLS is end to end: the proxy only carries bytes.

    outage_proxy.py PORT SCHEDULE

SCHEDULE is MODE:SECONDS,... for example  pass:30,blackhole:45,refuse:45,pass:90
  pass       tunnel to the real host
  blackhole  new connections are accepted and never answered; open tunnels go silent (bytes are dropped, nothing is
             closed), as when a link dies without a reset
  refuse     nothing listens: connections are refused and open tunnels are reset
The timetable starts when the proxy starts. Every change is printed with the elapsed time. After the last entry the
last mode stays.
"""
import asyncio
import sys
import time

MODES = ("pass", "blackhole", "refuse")


class State:
    mode = "pass"
    generation = 0
    tunnels = set()


async def pipe(src, dst, gen, tunnel):
    try:
        while True:
            data = await src.read(65536)
            if not data:
                break
            if State.generation != gen:
                if State.mode == "pass":
                    break  # an old tunnel does not come back to life
                continue  # blackhole: swallow the bytes
            dst.write(data)
            await dst.drain()
    except (ConnectionError, OSError, asyncio.CancelledError):
        pass
    finally:
        tunnel.discard(dst)
        try:
            dst.close()
        except OSError:
            pass


async def handle(reader, writer):
    gen = State.generation
    try:
        head = await reader.readuntil(b"\r\n\r\n")
        target = head.split(b"\r\n", 1)[0].split()[1].decode()
        host, _, port = target.rpartition(":")
        if State.mode == "blackhole":
            while State.generation == gen and not reader.at_eof():
                await asyncio.sleep(0.2)
            writer.close()
            return
        upstream_reader, upstream_writer = await asyncio.open_connection(host, int(port))
        writer.write(b"HTTP/1.1 200 Connection Established\r\n\r\n")
        await writer.drain()
        State.tunnels.add(writer)
        State.tunnels.add(upstream_writer)
        await asyncio.gather(pipe(reader, upstream_writer, gen, State.tunnels),
                             pipe(upstream_reader, writer, gen, State.tunnels))
    except (asyncio.IncompleteReadError, ConnectionError, OSError):
        pass
    finally:
        try:
            writer.close()
        except OSError:
            pass


async def main(port, schedule):
    start = time.monotonic()
    server = await asyncio.start_server(handle, "127.0.0.1", port)

    def say(text):
        print(f"[{time.monotonic() - start:7.1f} s] proxy: {text}", flush=True)

    say("listening on 127.0.0.1:%d" % port)
    for mode, seconds in schedule:
        if mode != State.mode or State.generation == 0:
            State.mode = mode
            State.generation += 1
            if mode == "refuse":
                server.close()  # not wait_closed(): it waits for every open connection to end
                for writer in list(State.tunnels):
                    writer.close()
            elif not server.sockets:
                server = await asyncio.start_server(handle, "127.0.0.1", port)
            say(f"mode {mode} for {seconds} s")
        await asyncio.sleep(seconds)
    say("schedule finished, staying in mode " + State.mode)
    await asyncio.sleep(3600)


if __name__ == "__main__":
    port = int(sys.argv[1])
    plan = []
    for item in sys.argv[2].split(","):
        name, seconds = item.split(":")
        if name not in MODES:
            sys.exit("unknown mode " + name)
        plan.append((name, int(seconds)))
    try:
        asyncio.run(main(port, plan))
    except KeyboardInterrupt:
        pass
