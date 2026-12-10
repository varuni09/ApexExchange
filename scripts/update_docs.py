#!/usr/bin/env python3
"""Fix stale status lines in README.md and ROADMAP.md. Run from the repo root."""
def fix(path, prefix, new_line):
    try:
        lines = open(path, encoding="utf-8").read().split("\n")
    except FileNotFoundError:
        print(f"{path}: NOT FOUND"); return
    hits = [i for i, l in enumerate(lines) if l.startswith(prefix)]
    if len(hits) != 1:
        print(f"{path}: expected 1 line starting with {prefix!r}, found {len(hits)}; unchanged"); return
    if lines[hits[0]] == new_line:
        print(f"{path}: already up to date: {prefix!r}"); return
    lines[hits[0]] = new_line
    open(path, "w", encoding="utf-8").write("\n".join(lines))
    print(f"{path}: updated line {hits[0]+1}: {prefix!r}")

fix("README.md", "| Networking: TCP server",
    "| Networking: TCP server (epoll, framing), journaled commands, group commit (545x over sync-per-command, "
    "WSL2 virtual disk), journal pipeline mode (SPSC queue + journal thread), UDP market-data feed with gap "
    "detection and retransmit | ✅ Implemented, localhost only. See experiments 007-009 and `docs/reliability.md` |")
fix("README.md", "| Strategy simulation sandbox",
    "| Strategy simulation sandbox (portfolio tracker, seeded simulator, TWAP, market maker) | "
    "✅ Implemented on synthetic order flow only; says nothing about real markets (experiment 010) |")
fix("ROADMAP.md", "| 7b |",
    "| 7b | Fault-injection suite across modules (tracked in docs/reliability.md) | In progress |")
