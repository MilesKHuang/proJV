#!/usr/bin/env python3
"""Check the dependency tree: which module may include which.

Design 11 section 3.2. The tree is not a link boundary -- proJV_lib is one library
-- it is a rule about directories and includes, and this is the rule, executable:

    view -> core -> client | platform -> common
    tools -> core
    tui and studio sit on top of everything; nothing includes them back.

Every violation is printed with file:line. Edges that are deliberate live in
EXCEPTIONS with their reason, so a new violation cannot hide behind an old one.

  python scripts/dev/check_deps.py             # report, exit 1 on violations
  python scripts/dev/check_deps.py --list-all  # the exceptions, with reasons

The count is not the point; the direction is. When it reaches zero without adding
exceptions, the tree in section 3.2 is a fact rather than an intention.
"""
import argparse
import io
import os
import re
import sys

INCLUDE_RE = re.compile(r'^\s*#\s*include\s+"([^"]+)"')
MODULES = ('common', 'client', 'core', 'platform', 'tools', 'tui', 'view', 'studio', 'sdk')

ALLOWED = {
    'common': set(),
    'client': {'common'},
    'platform': {'common'},
    'core': {'common', 'client', 'platform'},
    'tools': {'common', 'client', 'platform', 'core'},
    'view': {'common', 'client', 'platform', 'core'},
    # sdk -- the embedding surface (design "SDK / HarnessCore"). It sits on the
    # engine like view/ does: it may name core, client, platform and common, and it
    # may NOT name tools/ or view/ (the assembly inside the SDK does the tool
    # registration; the SDK must not reach around it).
    'sdk': {'common', 'client', 'platform', 'core'},
    'tui': set(MODULES) - {'tui'},
    'studio': set(MODULES) - {'studio'},
}

# (file under src/, target under src/ or its prefix, why). The target may be a
# prefix: ('core/runtime/session_runtime_tools.cpp', 'tools/') allows every tool.
EXCEPTIONS = {
    ('sdk/tools.cpp', 'tools/'):
        'the one assembly point: it puts the tools into the registry (design 02 moved it\n         out of core, which may not name tools/)',
}


def repo_root():
    here = os.path.dirname(os.path.abspath(__file__))
    return os.path.dirname(os.path.dirname(here))


def module_of(rel):
    parts = rel.split('/')
    if len(parts) >= 2 and parts[0] == 'src' and parts[1] in MODULES:
        return parts[1]
    return None


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument('--list-all', action='store_true')
    args = ap.parse_args()
    if args.list_all:
        for (f, t), why in sorted(EXCEPTIONS.items()):
            print('%-46s %-22s %s' % (f, t, why))
        return 0

    root = repo_root()
    violations = []
    exceptions_used = set()
    for dirpath, dirnames, filenames in os.walk(os.path.join(root, 'src')):
        dirnames[:] = [d for d in dirnames if d != 'build']
        for name in sorted(filenames):
            if not name.endswith(('.h', '.hpp', '.cpp')):
                continue
            full = os.path.join(dirpath, name)
            rel = os.path.relpath(full, root).replace('\\', '/')
            src_mod = module_of(rel)
            if src_mod is None:
                continue
            with io.open(full, encoding='utf-8', errors='replace') as fh:
                for lineno, line in enumerate(fh, 1):
                    m = INCLUDE_RE.match(line)
                    if not m:
                        continue
                    target = m.group(1)
                    landed = None
                    for cand in (os.path.dirname(rel), 'src'):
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
                    rel_key = rel[len('src/'):]
                    hit = [k for k in EXCEPTIONS if k[0] == rel_key and target.startswith(k[1])]
                    if hit:
                        exceptions_used.update(hit)
                        continue
                    violations.append('%s:%d  %s -> %s' % (rel, lineno, src_mod, landed))

    for key in EXCEPTIONS:
        if key not in exceptions_used:
            print('STALE exception: %s -> %s' % key)
    for v in violations:
        print('VIOLATION', v)
    print('%d violation(s), %d of %d declared exception edge(s) firing'
          % (len(violations), len(exceptions_used), len(EXCEPTIONS)))
    return 1 if violations else 0


if __name__ == '__main__':
    sys.exit(main())
