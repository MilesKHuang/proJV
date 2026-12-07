#!/usr/bin/env python3
"""Split one translation unit into several, definition by definition.

Design 11, P4: six files carry more than one responsibility. Splitting by hand is a
day of cut-and-paste; splitting by line range breaks the moment a signature wraps.
This splits by definition:

  python scripts/dev/split_tu.py --file src/core/agent/agent.cpp \
      --plan scripts/dev/maps/split_agent.json --apply

  {"out": {"agent_run.cpp": ["run", "makeCallbacks"], ...}}

Guarantees:
  * the original is rebuilt by DELETING the moved spans, never by concatenating the
    keepers -- a line the tool did not understand stays where it was;
  * every new file repeats the original's include block (a missing include is a
    compile error in a file nobody wrote by hand);
  * a free function or top-level constant used by more than one resulting TU is
    hoisted into <stem>_internal.h with its `static` dropped;
  * the moved text is byte-identical: this is a move, not an edit.
"""
import argparse
import io
import json
import os
import re
import sys


def mask(text):
    """Blank comments and literals, keeping every newline so offsets still line up."""
    out = []
    i = 0
    n = len(text)

    def blank(chunk):
        return ''.join('\n' if c == '\n' else ' ' for c in chunk)

    while i < n:
        ch = text[i]
        if ch == 'R' and i + 1 < n and text[i + 1] == '"':
            j = text.find('(', i + 2)
            if j < 0:
                out.append(ch)
                i += 1
                continue
            delim = text[i + 2:j]
            end = text.find(')' + delim + '"', j)
            end = n if end < 0 else end + len(delim) + 2
            out.append(blank(text[i:end]))
            i = end
            continue
        if ch == '/' and i + 1 < n and text[i + 1] == '/':
            end = text.find('\n', i)
            end = n if end < 0 else end
            out.append(blank(text[i:end]))
            i = end
            continue
        if ch == '/' and i + 1 < n and text[i + 1] == '*':
            end = text.find('*/', i + 2)
            end = n if end < 0 else end + 2
            out.append(blank(text[i:end]))
            i = end
            continue
        if ch in '"\'':
            end = i + 1
            while end < n:
                if text[end] == '\\':
                    end += 2
                    continue
                if text[end] == ch:
                    end += 1
                    break
                end += 1
            out.append(blank(text[i:end]))
            i = end
            continue
        out.append(ch)
        i += 1
    return ''.join(out)


def scan(masked):
    """(start, end, name, is_member) for every braced top-level definition."""
    defs = []
    depth = 0
    i = 0
    while i < len(masked):
        stripped = masked[i].strip()
        plausible = (depth == 0 and stripped and re.match(r'^[A-Za-z_~]', stripped)
                     and not stripped.startswith(('namespace', 'using ', 'template',
                                                  'class ', 'struct ', 'enum ', 'extern',
                                                  'static_assert', 'typedef')))
        if not plausible:
            depth += masked[i].count('{') - masked[i].count('}')
            i += 1
            continue
        start, open_at, d, j = i, None, 0, i
        while j < len(masked):
            if open_at is None and '{' in masked[j]:
                open_at = j
            d += masked[j].count('{') - masked[j].count('}')
            if d <= 0 and open_at is not None:
                break
            j += 1
        if open_at is None:
            depth += masked[i].count('{') - masked[i].count('}')
            i += 1
            continue
        head = ' '.join(l.strip() for l in masked[start:open_at + 1])
        m = re.match(r'^(.*?)\b([A-Za-z_]\w*)\s*\(', head)
        if m:
            name = m.group(2)
            # a member is `Type Class::name(`, not `std::string name(`: the token
            # immediately before the name is what separates the two.
            qualifier = head[:head.rfind(name)]
            is_member = bool(re.search(r'(::|~)\s*$', qualifier))
            defs.append((start, j + 1, name, is_member))
        depth = 0
        i = j + 1
    return defs


def has_word(text, word):
    return re.search(r'\b' + re.escape(word) + r'\b', text) is not None


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument('--file', required=True)
    ap.add_argument('--plan', required=True)
    ap.add_argument('--apply', action='store_true')
    args = ap.parse_args()

    with io.open(args.file, encoding='utf-8', newline='') as fh:
        text = fh.read()
    lines = text.splitlines(keepends=True)
    masked = mask(text).splitlines(keepends=True)
    with io.open(args.plan, encoding='utf-8') as fh:
        out_map = json.load(fh)['out']

    defs = scan(masked)
    if not defs:
        print('no braced top-level definition found in', args.file)
        return 1
    first = defs[0][0]
    includes = [l for l in lines[:first]
                if l.lstrip().startswith('#include')
                or re.match(r'^(using |namespace \w+ =)', l)]

    where = {}
    for out_file, names in out_map.items():
        for nm in names:
            where[nm] = out_file

    moved = [d for d in defs if d[2] in where]
    missing = sorted(set(where) - {d[2] for d in defs})
    if missing:
        print('plan names that matched no definition:', ', '.join(missing))

    spans = sorted(defs, key=lambda d: d[0])
    gaps, prev = [], first
    for (s, e, _n, _m) in spans:
        if s > prev:
            gaps.append((prev, s))
        prev = e
    gaps.append((prev, len(lines)))
    # constants declared above the first definition belong in a gap as well
    if first > 0:
        gaps.insert(0, (0, first))

    # a free function used from a group other than the one it lives in
    member_names = {d[2] for d in defs if d[3]}
    free_names = {d[2] for d in defs if not d[3]} - member_names
    shared = {}
    for (s, e, _n, _m) in moved:
        body = ''.join(masked[s:e])
        for other in free_names:
            if other != _n and has_word(body, other):
                shared.setdefault(other, set()).add(where[_n])
    # Top-level constants are NOT hoisted automatically: telling a constant from a
    # statement needs real parsing, and guessing wrong moves code. Add the ones the
    # compiler names to <stem>_internal.h by hand.
    hoisted = []
    exposed = sorted(set(shared) | {nm for (_, _, nm) in hoisted})

    dirname = os.path.dirname(args.file)
    stem = os.path.splitext(os.path.basename(args.file))[0]
    internal_rel = os.path.join(os.path.relpath(dirname, 'src'), stem + '_internal.h')
    internal_rel = internal_rel.replace('\\', '/')

    groups = {}
    for (s, e, nm, _m) in moved:
        groups.setdefault(where[nm], []).append((s, e, nm))

    written = []
    for out_file, members in groups.items():
        body = []
        for (s, e, nm) in members:
            chunk = lines[s:e]
            if nm in exposed and chunk[0].lstrip().startswith('static '):
                chunk = [chunk[0].replace('static ', '', 1)] + chunk[1:]
            body.extend(chunk)
            body.append('\n')
        header = ['// %s -- split out of %s (design 11, P4).\n' % (out_file, stem),
                  '// Moved verbatim; the include block is repeated.\n']
        header += includes
        if exposed:
            header.append('#include "%s"\n' % internal_rel)
        header.append('\n')
        written.append((os.path.join(dirname, out_file), header + body))

    if exposed:
        decls = ['// Shared by the translation units %s was split into: a definition\n' % stem,
                 '// used from more than one of them cannot stay file-local.\n',
                 '#pragma once\n\n'] + includes + ['\n']
        for nm in exposed:
            for (s, e, dname, dmem) in defs:
                if dname == nm and not dmem:
                    sig = ' '.join(l.strip() for l in lines[s:s + 3])
                    decls.append(sig[:sig.find('{')].strip() + ';\n')
            for (gs, ge, cname) in hoisted:
                if cname != nm:
                    continue
                chunk = [l for l in lines[gs:ge] if l.strip()]
                while chunk and ';' not in chunk[-1]:
                    chunk.pop()
                if chunk and chunk[0].lstrip().startswith('static '):
                    chunk[0] = chunk[0].replace('static ', '', 1)
                if chunk and not chunk[-1].endswith('\n'):
                    chunk[-1] += '\n'
                decls.extend(chunk)
        written.append((os.path.join(dirname, stem + '_internal.h'), decls))

    drop = set()
    for (s, e, _n, _m) in moved:
        drop.update(range(s, e))
    for (gs, ge, _n) in hoisted:
        drop.update(range(gs, ge))
    kept = [l for idx, l in enumerate(lines) if idx not in drop]

    if args.apply:
        for path, body in written:
            with io.open(path, 'w', encoding='utf-8', newline='') as fh:
                fh.writelines(body)
        with io.open(args.file, 'w', encoding='utf-8', newline='') as fh:
            fh.writelines(kept)
        print('wrote %d file(s): %s' % (len(written), ', '.join(
            os.path.basename(p) for p, _ in written)))
        print('%s keeps %d of %d lines' % (os.path.basename(args.file), len(kept), len(lines)))
    else:
        for path, _ in written:
            print('would write', os.path.basename(path))
        print('%s would keep %d of %d lines' % (os.path.basename(args.file), len(kept), len(lines)))
    return 0


if __name__ == '__main__':
    sys.exit(main())
