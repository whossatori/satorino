#!/usr/bin/env python3
# SPDX-FileCopyrightText: 2026 Satorino contributors
#
# SPDX-License-Identifier: MIT
"""Measures how fast satorino.exe handles a busy chat (Windows only).

Starts the app with an empty profile and connects it to a fake chat server in
this script, so neither Twitch nor the real settings are involved. The server
fills a chat with messages, then sends bursts of them. It pings the app all the
time, and the app answers once its main thread is free, so a slow answer means
that the window was frozen.

    python .CI/satorino-speed-test.py path/to/satorino.exe --kept 1000 30000
"""

import argparse
import asyncio
import ctypes
import json
import os
import random
import subprocess
import sys
import tempfile
import time
import uuid
from ctypes import wintypes
from pathlib import Path

CHANNEL = "satorino_speed_test"
WORDS = "LUL that was so good xd no way chat look at this clip man W L".split()
BURST = 90


class MemoryCounters(ctypes.Structure):
    _fields_ = [("cb", wintypes.DWORD), ("faults", wintypes.DWORD)] + [
        (name, ctypes.c_size_t)
        for name in (
            "peak_working_set", "working_set", "peak_paged", "paged",
            "peak_nonpaged", "nonpaged", "pagefile", "peak_pagefile",
            "private",
        )
    ]


def cpu_seconds(process):
    times = [wintypes.FILETIME() for _ in range(4)]
    ctypes.windll.kernel32.GetProcessTimes(
        wintypes.HANDLE(int(process._handle)), *map(ctypes.byref, times)
    )
    return sum((t.dwHighDateTime << 32) + t.dwLowDateTime for t in times[2:]) / 1e7


def private_mb(process):
    counters = MemoryCounters()
    counters.cb = ctypes.sizeof(counters)
    ctypes.windll.psapi.GetProcessMemoryInfo(
        wintypes.HANDLE(int(process._handle)), ctypes.byref(counters), counters.cb
    )
    return counters.private / 2**20


def chat_message(i):
    user = f"user{i % 977}"
    text = " ".join(random.choices(WORDS, k=random.randint(1, 9)))
    return (
        f"@badge-info=;badges=;color=#{(i * 7919) % 0xFFFFFF:06X};"
        f"display-name={user};emotes=;id={uuid.uuid4()};mod=0;room-id=1;"
        f"subscriber=0;tmi-sent-ts={int(time.time() * 1000)};turbo=0;"
        f"user-id={1000 + i % 977};user-type= :{user}!{user}@{user}"
        f".tmi.twitch.tv PRIVMSG #{CHANNEL} :{text} {i}\r\n"
    )


def write_profile(folder, kept, smooth, tabs):
    settings = Path(folder, "Chatterino2", "Settings")
    settings.mkdir(parents=True)
    (settings / "settings.json").write_text(json.dumps({
        "misc": {
            "scrollback": {"splitLimit": kept},
            "twitch": {"loadMessageHistoryOnConnect": False},
        },
        "satorino": {"chat": {"steadyFlow": str(smooth)}},
    }))

    def tab(name):
        return {"selected": name == CHANNEL, "splits2": {
            "type": "split",
            "data": {"type": "twitch", "name": name},
            "flexh": 1, "flexv": 1, "filters": [],
        }}

    (settings / "window-layout.json").write_text(json.dumps({"windows": [{
        "type": "main", "x": 60, "y": 60, "width": 400, "height": 700,
        "tabs": [tab(CHANNEL)] + [tab(f"{CHANNEL}_{i}") for i in range(1, tabs)],
    }]}))


async def measure(exe, kept, smooth, rounds, messages, tabs):
    result = asyncio.get_running_loop().create_future()
    process = None
    tasks = set()

    async def run(writer, pong):
        async def send(data):
            start = time.perf_counter()
            pong.clear()
            writer.write(data.encode() + b"PING :speed\r\n")
            await pong.wait()
            return (time.perf_counter() - start) * 1000

        await asyncio.sleep(4)
        sent = 0
        cpu = cpu_seconds(process)
        start = time.perf_counter()
        while sent < messages:
            count = min(500, messages - sent)
            await send("".join(chat_message(sent + i) for i in range(count)))
            sent += count
        fill = time.perf_counter() - start
        await asyncio.sleep(1)
        fill_cpu = cpu_seconds(process) - cpu

        cpu = cpu_seconds(process)
        bursts = []
        for _ in range(rounds):
            burst = "".join(chat_message(sent + i) for i in range(BURST))
            sent += BURST
            freeze = await send(burst)
            end = time.perf_counter() + 1
            while time.perf_counter() < end:
                freeze = max(freeze, await send(""))
                await asyncio.sleep(0.005)
            bursts.append(freeze)
        bursts.sort()
        result.set_result({
            "kept": kept,
            "fill": messages / fill,
            "fill_cpu": fill_cpu / messages * 1e6,
            "median": bursts[len(bursts) // 2],
            "worst": bursts[-1],
            "cpu": (cpu_seconds(process) - cpu) / (rounds * BURST) * 1e6,
            "memory": private_mb(process),
        })

    async def client(reader, writer):
        pong = asyncio.Event()
        nick = "justinfan"
        joined = False
        try:
            while line := (await reader.readline()).decode().strip():
                command, _, rest = line.partition(" ")
                if command == "NICK":
                    nick = rest
                    writer.write(
                        f":tmi.twitch.tv 001 {nick} :Welcome, GLHF!\r\n"
                        f":tmi.twitch.tv 376 {nick} :>\r\n".encode())
                elif command == "PING":
                    writer.write(
                        f":tmi.twitch.tv PONG tmi.twitch.tv {rest}\r\n".encode())
                elif command == "PONG":
                    pong.set()
                elif (command == "JOIN" and not joined
                      and f"#{CHANNEL}" in rest.split(",")):
                    joined = True
                    writer.write((
                        f":{nick}!{nick}@{nick}.tmi.twitch.tv JOIN #{CHANNEL}\r\n"
                        "@emote-only=0;followers-only=-1;r9k=0;room-id=1;slow=0;"
                        f"subs-only=0 :tmi.twitch.tv ROOMSTATE #{CHANNEL}\r\n"
                    ).encode())
                    tasks.add(asyncio.create_task(run(writer, pong)))
        except ConnectionError:
            pass

    server = await asyncio.start_server(client, "127.0.0.1", 0)
    port = server.sockets[0].getsockname()[1]
    with tempfile.TemporaryDirectory(ignore_cleanup_errors=True) as profile:
        write_profile(profile, kept, smooth, tabs)
        process = subprocess.Popen(
            [exe, "--portable", "--satorino-skip-update"],
            cwd=Path(exe).parent,
            env=os.environ | {
                "APPDATA": profile,
                "CHATTERINO2_TWITCH_SERVER_HOST": "127.0.0.1",
                "CHATTERINO2_TWITCH_SERVER_PORT": str(port),
                "CHATTERINO2_TWITCH_SERVER_SECURE": "false",
            },
        )
        try:
            return await asyncio.wait_for(result, 180)
        finally:
            process.kill()
            process.wait()
            for task in tasks:
                task.cancel()
            server.close()


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("exe", type=lambda p: str(Path(p).resolve()))
    parser.add_argument("--kept", type=int, nargs="+", default=[1000, 30000])
    parser.add_argument("--rounds", type=int, default=7)
    parser.add_argument("--messages", type=int,
                        help="messages to send first, --kept by default")
    parser.add_argument("--steady", type=int, default=0,
                        help="steady flow setting in milliseconds")
    parser.add_argument("--tabs", type=int, default=1,
                        help="how many tabs are open, all but one are empty")
    args = parser.parse_args()

    lines = [
        "| Tabs, messages kept | Filling (messages/s) "
        "| Longest freeze in a burst of 90 (median / worst) "
        "| CPU per message (filling / bursts) | Memory |",
        "|---|---|---|---|---|",
    ]
    for kept in args.kept:
        r = asyncio.run(measure(args.exe, kept, args.steady, args.rounds,
                                args.messages or kept, args.tabs))
        lines.append(
            f"| {args.tabs}, {kept:,} | {r['fill']:,.0f} "
            f"| {r['median']:.0f} / {r['worst']:.0f} ms | {r['fill_cpu']:.0f} / {r['cpu']:.0f} µs "
            f"| {r['memory']:.0f} MB |")
    print("\n".join(lines))


if __name__ == "__main__":
    sys.stdout.reconfigure(encoding="utf-8")
    main()
