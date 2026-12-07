#!/usr/bin/env python3
"""Report quoted #include lines in src/ and tests/ that resolve to nothing.

After the include convergence (design 11, P3) every project include is a path
relative to src/, so an include either resolves under src/ or it belongs to a
third-party header (external/, FTXUI, ImGui, SQLiteCpp, doctest, system). Anything
else is a leftover from a move, and it is the one mistake the compiler reports one
file at a time.

  python scripts/dev/check_includes.py          # report
  python scripts/dev/check_includes.py --quiet   # exit code only
"""
import argparse
import os
import re
import sys

INCLUDE_RE = re.compile(r'^\s*#\s*include\s+"([^"]+)"')
SOURCE_EXTS = (".h", ".hpp", ".c", ".cc", ".cpp", ".inl")
# Headers that come from a directory that is not src/ (and so is not our business).
EXTERNAL_ROOTS = ("external/", "ftxui/", "imgui", "doctest", "sqlite3", "toml",
                  "json")


def repo_root():
    here = os.path.dirname(os.path.abspath(__file__))
    return os.path.dirname(os.path.dirname(here))


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument("--quiet", action="store_true")
    args = ap.parse_args()
    root = repo_root()
    bad = []
    for top in ("src", "tests"):
        for dirpath, dirnames, filenames in os.walk(os.path.join(root, top)):
            dirnames[:] = [d for d in dirnames if d not in ("build", "__pycache__")]
            for name in filenames:
                if not name.endswith(SOURCE_EXTS):
                    continue
                full = os.path.join(dirpath, name)
                rel = os.path.relpath(full, root).replace("\\", "/")
                with open(full, encoding="utf-8", errors="replace") as fh:
                    for lineno, line in enumerate(fh, 1):
                        m = INCLUDE_RE.match(line)
                        if not m:
                            continue
                        target = m.group(1)
                        if target.startswith(EXTERNAL_ROOTS):
                            continue
                        for cand in (os.path.dirname(rel), "src"):
                            if os.path.isfile(os.path.join(root, cand, target)):
                                break
                        else:
                            bad.append("%s:%d: %s" % (rel, lineno, target))
    if bad and not args.quiet:
        for b in bad:
            print(b)
    print("%d unresolved quoted include(s)" % len(bad))
    return 1 if bad else 0


if __name__ == "__main__":
    sys.exit(main())
