#!/usr/bin/env python3
"""Reduce the captured request bodies to the part a refactor can actually break.

The full bodies cannot be a baseline: the system prompt carries the workspace path,
the date and the repository state, so every commit would change them. What has to
stay stable is the *shape* of the request -- the model, the sampling parameters, the
tool names the model is offered, and the role sequence of the messages. That is
exactly what a rename (run_skill -> run_squad) or a per-turn injection changes, and
nothing else in this program can change it.

  python scripts/dev/request_shape.py <captures.jsonl> <out.jsonl>
"""
import io
import json
import sys


def shape(rec):
    body = json.loads(rec["body"])
    messages = body.get("messages", [])
    return {
        "n": rec.get("n"),
        "model": body.get("model"),
        "stream": body.get("stream"),
        "max_tokens": body.get("max_tokens"),
        "temperature": body.get("temperature"),
        "tools": [t.get("function", {}).get("name") for t in body.get("tools", [])],
        "roles": [m.get("role") for m in messages],
        "system_messages": sum(1 for m in messages if m.get("role") == "system"),
    }


def main():
    if len(sys.argv) != 3:
        print(__doc__)
        return 2
    out = []
    with io.open(sys.argv[1], encoding="utf-8") as fh:
        for line in fh:
            line = line.strip()
            if not line:
                continue
            out.append(shape(json.loads(line)))
    with io.open(sys.argv[2], "w", encoding="utf-8", newline="\n") as fh:
        for rec in out:
            fh.write(json.dumps(rec, sort_keys=True) + "\n")
    print("%d request(s) reduced to their shape" % len(out))
    return 0


if __name__ == "__main__":
    sys.exit(main())
