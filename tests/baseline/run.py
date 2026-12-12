#!/usr/bin/env python3
"""The four "behaviour must not change" baselines, in one cross-platform script.

    python tests/baseline/run.py --record
    python tests/baseline/run.py --check

This is the same gate the PowerShell version implemented, ported so a Linux CI can run it:
the differences between the two shells (paths, hashing, process control) were the only
reason the gate was Windows-only, and a gate that cannot run everywhere is a gate that
protects one developer.

--record writes tests/baseline/; --check regenerates into build/baseline/run and compares,
printing OK/DIFF per artifact and exiting 1 on any difference.
"""
import hashlib
import os
import re
import shutil
import socket
import subprocess
import sys
import time
from pathlib import Path

ROOT = Path(__file__).resolve().parents[2]  # repo root
BUILD = ROOT / "build"
RELEASE = BUILD / "Release"
BASE = BUILD / "baseline"
BIN = BASE / "bin"
WS = BASE / "ws"
RUN = BASE / "run"
REF = ROOT / "tests" / "baseline"
PORT = 8795

EXES = ["projv_tui", "projv_studio"]


def exe(name: str) -> Path:
    for suffix in (".exe", ""):
        candidate = BIN / (name + suffix)
        if candidate.exists():
            return candidate
    raise SystemExit(f"missing binary: {name}")


def ensure_dirs() -> None:
    for d in (BIN, WS, RUN, REF):
        d.mkdir(parents=True, exist_ok=True)


def copy_binaries() -> None:
    for name in EXES:
        src = None
        for suffix in (".exe", ""):
            candidate = RELEASE / (name + suffix)
            if candidate.exists():
                src = candidate
                break
        if src is None:
            raise SystemExit(f"build first: {RELEASE / name} not found")
        shutil.copy2(src, BIN / src.name)


def prepare_projv_files() -> Path:
    """An isolated projv_files: volatile state cleared, prompts/squads/skills re-copied."""
    pf = BIN / "projv_files"
    pf.mkdir(parents=True, exist_ok=True)
    for volatile in ("sessions", "daily", "snapshots", "logs"):
        shutil.rmtree(pf / volatile, ignore_errors=True)
    for sub in ("prompts", "squads", "skills", "theme", "pytool"):
        src = RELEASE / "projv_files" / sub
        dst = pf / sub
        if src.exists():
            shutil.rmtree(dst, ignore_errors=True)  # Copy-Item nesting bug, paid for once
            shutil.copytree(src, dst)
    (pf / "config.toml").write_text(
        'api_key = "baseline-dummy-key"\n'
        'model = "deepseek-v4-flash"\n'
        f'base_url = "http://127.0.0.1:{PORT}"\n'
        "max_tokens = 4096\ntemperature = 0.0\nreasoning_effort = \"max\"\ncontext_window = 0\n",
        encoding="utf-8",
    )
    return pf


PNG_1x1 = bytes([
    0x89, 0x50, 0x4E, 0x47, 0x0D, 0x0A, 0x1A, 0x0A, 0x00, 0x00, 0x00, 0x0D,
]) + b"IHDR" + bytes([0, 0, 0, 1, 0, 0, 0, 1, 8, 6, 0, 0, 0, 0x1F, 0x15, 0xC4, 0x89]) + \
    bytes([0, 0, 0, 0]) + b"IEND" + bytes([0xAE, 0x42, 0x60, 0x82])


def wait_for_port(port: int, timeout: float = 5.0) -> None:
    deadline = time.time() + timeout
    while time.time() < deadline:
        with socket.socket() as s:
            s.settimeout(0.1)
            if s.connect_ex(("127.0.0.1", port)) == 0:
                return
        time.sleep(0.1)


def artifact_event_stream(captures: Path) -> None:
    (WS / "shot.png").write_bytes(PNG_1x1)
    server = subprocess.Popen(
        [sys.executable, str(ROOT / "tests" / "e2e" / "fake_server.py"), str(PORT), str(captures)],
        stdout=subprocess.DEVNULL, stderr=subprocess.DEVNULL,
    )
    try:
        wait_for_port(PORT)
        done = subprocess.run(
            [str(exe("projv_tui")), "run", "-p", "baseline probe: describe shot.png",
             "--jsonl", "--no-ts", "--max-turns", "4"],
            cwd=WS, capture_output=True,
        )
    finally:
        server.terminate()
        server.wait(timeout=10)
    text = (done.stdout + done.stderr).decode("utf-8", "replace")
    # A session id carries the wall clock; everything else is a function of the request.
    text = re.sub(r"session_\d{8}_\d{6}", "session_FIXED", text)
    write_canonical(RUN / "event_stream.jsonl", text)


def artifact_view_model() -> None:
    out = RUN / "view_model.json"
    subprocess.run([str(exe("projv_studio")), "--demo-chat", "--dump-view-model", str(out)],
                   capture_output=True)
    if not out.exists():
        raise SystemExit("the studio did not write the view model")
    text = out.read_text(encoding="utf-8")
    # Today's date and ISO week, the due-task seed and the queue depth are functions of
    # WHEN the baseline ran. Pin them; the shape stays in the comparison.
    text = re.sub(r"\d{4}-\d{2}-\d{2}", "DATE", text)
    text = re.sub(r"\d{4}-W\d{2}", "WEEK", text)
    text = re.sub(r'"text": "\[news-[^"]*"', '"text": "DAILY_SEED"', text)
    text = re.sub(r'"queued": \d+', '"queued": Q', text)
    write_canonical(out, text)


def artifact_request_shape(captures: Path) -> None:
    out = RUN / "request_shape.jsonl"
    subprocess.run([sys.executable, str(Path(__file__).resolve().parent / "request_shape.py"),
                    str(captures), str(out)], capture_output=True)
    if not out.exists():
        raise SystemExit("request_shape.py wrote nothing")


def artifact_counts() -> None:
    listing = subprocess.run(["ctest", "--test-dir", str(BUILD), "-C", "Release", "-N"],
                             capture_output=True, text=True).stdout
    m = re.search(r"Total Tests:\s*(\d+)", listing)
    entries = m.group(1) if m else "0"
    cases = 0
    for t in ("engine", "tools", "client", "view", "studio"):
        for suffix in (".exe", ""):
            path = BUILD / "tests" / "Release" / f"projv_tests_{t}{suffix}"
            if path.exists():
                out = subprocess.run([str(path), "--count"], capture_output=True, text=True).stdout
                mm = re.search(r"test cases passing the current filters:\s*(\d+)", out)
                if mm:
                    cases += int(mm.group(1))
                break
    write_canonical(RUN / "counts.txt", f"ctest_entries: {entries}\ndoctest_cases: {cases}")


def write_canonical(path: Path, text: str) -> None:
    """LF, exactly one trailing newline, no blank lines at the end.

    The reference files travel between a Windows developer and a Linux CI, so the bytes have
    to be a function of the content and nothing else: CRLF, a stray trailing blank line or
    the shell that produced the text must not move the hash.
    """
    lines = [line.rstrip("\r") for line in text.replace("\r\n", "\n").split("\n")]
    while lines and not lines[-1].strip():
        lines.pop()
    path.write_text("\n".join(lines) + "\n", encoding="utf-8", newline="\n")


def sha(path: Path) -> str:
    return hashlib.sha256(path.read_bytes()).hexdigest()


def main() -> int:
    record = "--record" in sys.argv or "--check" not in sys.argv
    ensure_dirs()
    copy_binaries()
    prepare_projv_files()
    captures = BASE / "captures.jsonl"
    artifact_event_stream(captures)
    artifact_view_model()
    artifact_request_shape(captures)
    artifact_counts()

    names = ["event_stream.jsonl", "view_model.json", "request_shape.jsonl", "counts.txt"]
    if record:
        for n in names:
            shutil.copy2(RUN / n, REF / n)
        print("recorded baselines -> tests/baseline")
        for n in names:
            print(f"  {n:<20} {(RUN / n).stat().st_size:>8} bytes")
        return 0

    failed = 0
    for n in names:
        want, got = REF / n, RUN / n
        if not want.exists():
            print(f"MISSING  {n} (record first)")
            failed += 1
            continue
        if sha(want) == sha(got):
            print(f"OK       {n}")
            continue
        print(f"DIFF     {n}")
        failed += 1
        if n != "counts.txt":
            a = want.read_text(encoding="utf-8").splitlines()
            b = got.read_text(encoding="utf-8").splitlines()
            shown = 0
            for line in a:
                if line not in b and shown < 6:
                    print(f"         want only: {line[:120]}")
                    shown += 1
            for line in b:
                if line not in a and shown < 6:
                    print(f"         got  only: {line[:120]}")
                    shown += 1
        else:
            print("         expected: " + want.read_text(encoding="utf-8").replace("\n", "; "))
            print("         got:      " + got.read_text(encoding="utf-8").replace("\n", "; "))
    if failed:
        print(f"{failed} baseline(s) differ")
        return 1
    print("all baselines identical")
    return 0


if __name__ == "__main__":
    sys.exit(main())
