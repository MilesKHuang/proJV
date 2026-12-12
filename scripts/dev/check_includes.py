#!/usr/bin/env python3
"""Quoted-include gate: every #include "x/y.h" in our sources must land on a real file.

Two kinds of include live in this tree, and the gate has to know both:

  * ours, written relative to a source root ("core/agent/agent.h", "tui/app_tui.h");
  * the vendored ones, included by bare name: "json.hpp", "doctest/doctest.h",
    "ftxui/component/component.hpp".

So the candidate list is the includer's own directory, then each source root, then each
vendored include root. The vendored tree itself is never walked -- its includes are not ours
to resolve.

    python scripts/dev/check_includes.py
"""
import argparse
import io
import os
import re
import sys

INCLUDE_RE = re.compile(r'^\s*#\s*include\s+"([^"]+)"')
SOURCE_EXTS = ('.cpp', '.h', '.hpp', '.cc')
ROOTS = ('projv_harness', 'application', 'src', 'tests')
def vendor_roots(root):
    """Every directory under the vendored tree that an include could be written against.

    Discovered rather than listed: a new dependency (or a new subdirectory inside one)
    should not need this file edited before its includes resolve. `external/` itself is
    first, because `#include "json.hpp"` is written from there.
    """
    out = ["projv_harness/external"]
    base = os.path.join(root, "projv_harness", "external")
    if os.path.isdir(base):
        for name in sorted(os.listdir(base)):
            if not os.path.isdir(os.path.join(base, name)):
                continue
            for sub in ("", "include", "backends", "misc/cpp", "doctest"):
                rel = os.path.join("projv_harness", "external", name, sub).replace("\\", "/")
                if os.path.isdir(os.path.join(root, rel)):
                    out.append(rel)
    return tuple(out)


SKIP_DIRS = ('build', 'external', '__pycache__', '.git')


def repo_root():
    return os.path.abspath(os.path.join(os.path.dirname(__file__), '..', '..'))


def source_files(root):
    for top in ROOTS:
        base = os.path.join(root, top)
        if not os.path.isdir(base):
            continue
        for dirpath, dirnames, filenames in os.walk(base):
            dirnames[:] = [d for d in dirnames if d not in SKIP_DIRS]
            for name in filenames:
                if name.endswith(SOURCE_EXTS):
                    yield os.path.join(dirpath, name)


def resolve(root, directory, target):
    for cand in (directory,) + ROOTS + vendor_roots(root):
        p = os.path.normpath(os.path.join(cand, target)).replace('\\', '/')
        if os.path.isfile(os.path.join(root, p)):
            return p
    return None


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument('--quiet', action='store_true')
    args = ap.parse_args()
    root = repo_root()

    bad = []
    for full in source_files(root):
        rel = os.path.relpath(full, root).replace('\\', '/')
        directory = os.path.dirname(rel)
        with io.open(full, encoding='utf-8', errors='replace') as fh:
            for lineno, line in enumerate(fh, 1):
                m = INCLUDE_RE.match(line)
                if m and resolve(root, directory, m.group(1)) is None:
                    bad.append('%s:%d: %s' % (rel, lineno, m.group(1)))

    if bad and not args.quiet:
        for line in bad:
            print(line)
    print('%d unresolved quoted include(s)' % len(bad))
    return 1 if bad else 0


if __name__ == '__main__':
    sys.exit(main())
