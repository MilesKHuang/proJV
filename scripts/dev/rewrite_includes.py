#!/usr/bin/env python3
"""Rewrite one project's #include "..." lines after a file move.

The repository allows quoted includes through a handful of include roots
(${SRC_DIR}, ${SRC_DIR}/client, ${SRC_DIR}/tui, studio, ...). A quoted include
resolves first against the including file's own directory, then against those
roots. Moving a file without rewriting its includes therefore breaks the build
in a way that is tedious to fix by hand: 200 files, three spellings of the same
path ("agent.h", "core/agent.h", "tui/bubble_model.h").

This script resolves every quoted include against the OLD layout (the tree as it
is on disk right now), maps the file it lands on through a moves map, and writes
the include back as a path relative to src/ -- the single include root the tree
converges to (design 11, P3). Includes that resolve to nothing under src/ and
studio/ (system headers, external/, doctest) are left exactly as they are.

  python scripts/dev/rewrite_includes.py --map moves_p3.json --dry-run
  python scripts/dev/rewrite_includes.py --map moves_p3.json --apply

The moves map is JSON:

  {"files": {"studio/studio_app.cpp": "src/studio/studio_app.cpp", ...}}

An empty/missing entry means "this file did not move" (its own new path is used,
which is what keeps the script idempotent: a second run changes nothing).

Run it BEFORE `git mv`: resolution needs the old layout on disk.
"""

import argparse
import json
import os
import re
import subprocess
import sys

INCLUDE_RE = re.compile(r'^(\s*#\s*include\s+)"([^"]+)"(.*)$')
SOURCE_EXTS = (".h", ".hpp", ".c", ".cc", ".cpp", ".inl")


def repo_root():
    out = subprocess.run(["git", "rev-parse", "--show-toplevel"],
                         capture_output=True, text=True, check=True)
    return out.stdout.strip().replace("\\", "/")


def tracked_sources(root):
    """Every source file under src/ and tests/ (walked, not `git ls-files`: a
    file created in this very stage has to be rewritten too)."""
    files = []
    for top in ("src", "tests"):
        for dirpath, dirnames, filenames in os.walk(os.path.join(root, top)):
            dirnames[:] = [d for d in dirnames if d not in ("build", "__pycache__")]
            for name in filenames:
                if not name.endswith(SOURCE_EXTS):
                    continue
                rel = os.path.relpath(os.path.join(dirpath, name), root)
                files.append(rel.replace("\\", "/"))
    return files


def include_roots(root):
    """The include roots the build actually passes (see CMakeLists.txt)."""
    roots = ["src", "src/client", "src/tui", "src/core", "src/platform",
             "src/tools", "studio", "tests/unit", "tests"]
    return [r for r in roots if os.path.isdir(os.path.join(root, r))]


def resolve(root, includer, target, roots):
    """Where does `#include "target"` land in the OLD layout?"""
    candidates = [os.path.normpath(os.path.join(os.path.dirname(includer), target))]
    candidates += [os.path.normpath(os.path.join(r, target)) for r in roots]
    for c in candidates:
        c = c.replace("\\", "/")
        if os.path.isfile(os.path.join(root, c)):
            return c
    return None


def emit_path(new_path):
    """The include spelling for a file: its path relative to src/."""
    if new_path.startswith("src/"):
        return new_path[len("src/"):]
    return new_path


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument("--map", required=True, help="moves map JSON")
    ap.add_argument("--apply", action="store_true", help="write the files")
    ap.add_argument("--dry-run", action="store_true", help="report only")
    ap.add_argument("--quiet", action="store_true")
    args = ap.parse_args()

    root = repo_root()
    with open(args.map, "r", encoding="utf-8") as fh:
        moves = json.load(fh).get("files", {})
    moves = {k.replace("\\", "/"): v.replace("\\", "/") for k, v in moves.items()}

    roots = include_roots(root)
    files = tracked_sources(root)
    changed_files = 0
    changed_lines = 0
    samples = []

    for rel in files:
        abs_path = os.path.join(root, rel)
        with open(abs_path, "r", encoding="utf-8", newline="") as fh:
            lines = fh.readlines()
        touched = False
        for i, line in enumerate(lines):
            body = line.rstrip("\r\n")
            m = INCLUDE_RE.match(body)
            if not m:
                continue
            head, target, tail = m.group(1), m.group(2), m.group(3)
            landed = resolve(root, rel, target, roots)
            if landed is None:
                continue
            new_target = emit_path(moves.get(landed, landed))
            if new_target == target:
                continue
            lines[i] = head + '"' + new_target + '"' + tail + (
                "\r\n" if line.endswith("\r\n") else "\n")
            touched = True
            changed_lines += 1
            if len(samples) < 25:
                samples.append("%s: \"%s\" -> \"%s\"" % (rel, target, new_target))
        if touched:
            changed_files += 1
            if args.apply:
                with open(abs_path, "w", encoding="utf-8", newline="") as fh:
                    fh.writelines(lines)

    if not args.quiet:
        for s in samples:
            print(s)
        if changed_lines > len(samples):
            print("... and %d more lines" % (changed_lines - len(samples)))
    mode = "applied" if args.apply else "dry-run"
    print("%s: %d include lines in %d files (roots: %s)"
          % (mode, changed_lines, changed_files, ", ".join(roots)))
    if not args.apply and changed_lines:
        print("re-run with --apply to write them")
    return 0


if __name__ == "__main__":
    sys.exit(main())
