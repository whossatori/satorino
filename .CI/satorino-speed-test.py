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

With --live, it opens real Twitch chats next to each other instead (without an
account). The default ones belong to Twitch's own load tests and never stop.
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
# 2027-01-01: 20 messages/s from 20 users, the others 38 messages/s each
LIVE_CHANNELS = [
    "twitchmedia_qs_10", "tmiloadtesting3", "tmiloadtesting4",
    "tmiloadtesting5",
]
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


def write_profile(folder, kept, smooth, tabs, live=()):
    settings = Path(folder, "Chatterino2", "Settings")
    settings.mkdir(parents=True)
    (settings / "settings.json").write_text(json.dumps({
        "misc": {
            "scrollback": {"splitLimit": kept},
            "twitch": {"loadMessageHistoryOnConnect": False},
        },
        "satorino": {"chat": {"steadyFlow": str(smooth)}},
    }))

    def split(name):
        return {
            "type": "split",
            "data": {"type": "twitch", "name": name},
            "flexh": 1, "flexv": 1, "filters": [],
        }

    layout = [split(CHANNEL)]
    layout += [split(f"{CHANNEL}_{i}") for i in range(1, tabs)]
    if live:
        layout = [{
            "type": "horizontal", "flexh": 1, "flexv": 1,
            "items": [split(name) for name in live],
        }]

    (settings / "window-layout.json").write_text(json.dumps({"windows": [{
        "type": "main", "x": 60, "y": 60,
        "width": 400 * max(1, len(live)), "height": 700,
        "tabs": [{"selected": i == 0, "splits2": s} for i, s in enumerate(layout)],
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

        # Pings cost time as well, so there's only one per burst here
        cpu = cpu_seconds(process)
        for _ in range(rounds):
            await send("".join(chat_message(sent + i) for i in range(BURST)))
            sent += BURST
            await asyncio.sleep(0.4)
        burst_cpu = (cpu_seconds(process) - cpu) / (rounds * BURST) * 1e6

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
            "cpu": burst_cpu,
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


def window_of(process):
    """Returns the handle of the biggest visible window"""
    user32 = ctypes.windll.user32
    found = []

    @ctypes.WINFUNCTYPE(wintypes.BOOL, wintypes.HWND, wintypes.LPARAM)
    def visit(hwnd, _):
        pid = wintypes.DWORD()
        user32.GetWindowThreadProcessId(wintypes.HWND(hwnd), ctypes.byref(pid))
        if pid.value == process.pid and user32.IsWindowVisible(wintypes.HWND(hwnd)):
            rect = wintypes.RECT()
            user32.GetWindowRect(wintypes.HWND(hwnd), ctypes.byref(rect))
            area = (rect.right - rect.left) * (rect.bottom - rect.top)
            found.append((area, hwnd))
        return True

    user32.EnumWindows(visit, 0)
    return max(found, default=(0, None))[1]


def measure_live(exe, channels, kept, smooth, seconds):
    with tempfile.TemporaryDirectory(ignore_cleanup_errors=True) as profile:
        write_profile(profile, kept, smooth, 1, channels)
        process = subprocess.Popen(
            [exe, "--portable", "--satorino-skip-update"],
            cwd=Path(exe).parent,
            env=os.environ | {"APPDATA": profile},
        )
        try:
            time.sleep(15)
            window = window_of(process)
            if window is None:
                raise RuntimeError("The app has no window")
            answers = []
            cpu = cpu_seconds(process)
            start = time.perf_counter()
            while (now := time.perf_counter()) < start + seconds:
                # WM_NULL, answered as soon as the main thread is free
                ctypes.windll.user32.SendMessageTimeoutW(
                    wintypes.HWND(window), 0, 0, 0, 0, 10000, None)
                answers.append((time.perf_counter() - now) * 1000)
                time.sleep(0.005)
            used = (cpu_seconds(process) - cpu) / (time.perf_counter() - start)
            answers.sort()
            return {
                "cpu": used * 100,
                "p99": answers[int(len(answers) * 0.99)],
                "worst": answers[-1],
                "memory": private_mb(process),
            }
        finally:
            process.kill()
            process.wait()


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
    parser.add_argument("--live", nargs="*", metavar="CHANNEL",
                        help="open these Twitch chats, or the default ones")
    parser.add_argument("--seconds", type=int, default=30,
                        help="how long to measure with --live")
    args = parser.parse_args()

    if args.live is not None:
        channels = args.live or LIVE_CHANNELS
        r = measure_live(args.exe, channels, args.kept[0], args.steady,
                         args.seconds)
        print("| Live chats | CPU (of one core) "
              "| Wait for the window (99% / worst) | Memory |")
        print("|---|---|---|---|")
        print(f"| {len(channels)} | {r['cpu']:.1f}% "
              f"| {r['p99']:.0f} / {r['worst']:.0f} ms | {r['memory']:.0f} MB |")
        return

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
