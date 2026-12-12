#!/usr/bin/env python3
"""Check the dependency tree: which module may include which.

Design 11 section 3.2. The tree is not a link boundary -- projv_lib is one library -- it is a
rule about directories and includes, and this is the rule, executable:

    view -> core -> client | platform -> common
    tools -> core
    sdk sits on the engine like view does: core, client, platform, common
    tui and studio sit on top of everything; nothing includes them back.

Since the layout split (design 02, section 9) the modules live under two roots, so a module is
named by the path WITHOUT its root: `projv_harness/core/agent/agent.h` is `core`,
`application/tui/app_tui.cpp` is `tui`. An include is resolved as written -- the include roots
are exactly those two directories -- which is why `"core/..."` and `"tui/..."` both work.

Every violation is printed with file:line. Edges that are deliberate live in EXCEPTIONS with
their reason, so a new violation cannot hide behind an old one.

  python scripts/dev/check_deps.py             # report, exit 1 on violations
  python scripts/dev/check_deps.py --list-all  # the exceptions, with reasons

Two failure modes this file is written to avoid, both of which happened:
  * walking a root that no longer exists, so it opened nothing and reported a clean tree;
  * an exception naming a file that no longer exists, so its edge was never checked.
Both now fail: an empty scan returns 2, and a stale exception is a violation.
"""
import argparse
import io
import os
import re
import sys

INCLUDE_RE = re.compile(r'^\s*#\s*include\s+"([^"]+)"')
MODULES = ('common', 'client', 'core', 'platform', 'tools', 'tui', 'view', 'studio', 'sdk')
ROOTS = ('projv_harness', 'application')

ALLOWED = {
    'common': set(),
    'client': {'common'},
    'platform': {'common'},
    'core': {'common', 'client', 'platform'},
    'tools': {'common', 'client', 'platform', 'core'},
    'view': {'common', 'client', 'platform', 'core'},
    # sdk -- the embedding surface. It sits on the engine the way view/ does: core,
    # client, platform, common, and NOT tools/ or view/ (the engine's assembly point
    # registers the tools; the SDK must not reach around it).
    'sdk': {'common', 'client', 'platform', 'core'},
    'tui': set(MODULES) - {'tui'},
    'studio': set(MODULES) - {'studio'},
}

# (file WITHOUT its root, target prefix, why). The target may be a prefix: the assembly
# point may name every tool.
EXCEPTIONS = {
    ('sdk/tools.cpp', 'tools/'):
        'the one assembly point: it builds every tool into the registry, so it is the single '
        'file in the library that may name tools/ (design 11 P4, kept by design 02)',
}


def repo_root():
    here = os.path.dirname(os.path.abspath(__file__))
    return os.path.dirname(here)          # ci/ is one level below the root


def module_of(rel):
    """`projv_harness/core/x.h` -> core; `application/tui/y.cpp` -> tui; else None."""
    parts = rel.split('/')
    if len(parts) >= 3 and parts[0] in ROOTS and parts[1] in MODULES:
        return parts[1]
    return None


def strip_root(rel):
    parts = rel.split('/', 1)
    return parts[1] if len(parts) == 2 and parts[0] in ROOTS else rel


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument('--list-all', action='store_true')
    args = ap.parse_args()
    if args.list_all:
        for (f, t), why in sorted(EXCEPTIONS.items()):
            print('%-36s %-14s %s' % (f, t, why))
        return 0

    root = repo_root()
    violations = []
    exceptions_used = set()
    scanned = 0
    for source_root in ROOTS:
        base = os.path.join(root, source_root)
        for dirpath, dirnames, filenames in os.walk(base):
            # Vendored code follows its own rules; it is not ours to police.
            dirnames[:] = [d for d in dirnames if d not in ('build', 'external')]
            for name in sorted(filenames):
                if not name.endswith(('.h', '.hpp', '.cpp')):
                    continue
                full = os.path.join(dirpath, name)
                rel = os.path.relpath(full, root).replace('\\', '/')
                src_mod = module_of(rel)
                if src_mod is None:
                    continue
                scanned += 1
                with io.open(full, encoding='utf-8', errors='replace') as fh:
                    for lineno, line in enumerate(fh, 1):
                        m = INCLUDE_RE.match(line)
                        if not m:
                            continue
                        target = m.group(1)
                        landed = None
                        for cand in (os.path.dirname(rel), source_root):
                            p = os.path.normpath(os.path.join(cand, target)).replace('\\', '/')
                            if os.path.isfile(os.path.join(root, p)):
                                landed = p
                                break
                        if landed is None:
                            continue
                        dst_mod = module_of(landed)
                        if dst_mod is None or dst_mod == src_mod:
                            continue
                        if dst_mod in ALLOWED[src_mod]:
                            continue
                        rel_key = strip_root(rel)
                        hit = [k for k in EXCEPTIONS
                               if k[0] == rel_key and target.startswith(k[1])]
                        if hit:
                            exceptions_used.update(hit)
                            continue
                        violations.append('%s:%d  %s -> %s' % (rel, lineno, src_mod, landed))

    if scanned == 0:
        print('check_deps: opened no source file -- a root moved and this gate did not')
        return 2
    stale = [k for k in EXCEPTIONS if k not in exceptions_used]
    for key in stale:
        print('STALE exception (its edge no longer fires): %s -> %s' % key)
    for v in violations:
        print('VIOLATION', v)
    print('%d violation(s), %d of %d declared exception edge(s) firing, %d file(s) scanned'
          % (len(violations), len(exceptions_used), len(EXCEPTIONS), scanned))
    return 1 if (violations or stale) else 0


if __name__ == '__main__':
    sys.exit(main())
