# scripts/ — what each file is for, and who calls it

Every file here has a caller. Nothing is left over from an earlier layout; if a script stops
being called, it should be deleted rather than kept "in case", which is why the caller is
listed next to each one.

| File | What it does | Who calls it |
|---|---|---|
| `dev/check_deps.py` | Module dependency gate: `core` may not name `tools`, `tui`/`studio` may name anything, and one declared exception (the SDK's tool assembly) with its reason. `--self-test` checks the rules themselves. | `AGENTS.md`, `.github/workflows/ci.yml` |
| `dev/check_includes.py` | Every `#include "x/y.h"` in our sources must resolve. Walks the two source roots and the vendored include roots; the vendored tree itself is never checked. | `AGENTS.md`, CI |
| `dev/check_tests.py` | Every header must be reachable from a test file, or be listed in `NO_TEST.md` with a reason. | `AGENTS.md`, CI |
| `dev/gen_test_map.py` | Regenerates `docs/en|zh/dev-guide/test-map.md` from the tree (`--check` fails when stale). | `AGENTS.md`, CI, and after adding a test |
| `dev/baselines.py` | The four behaviour baselines (event stream, view model, request shape, counts): `--record` writes `tests/baseline/`, `--check` regenerates and compares byte-for-byte. | `AGENTS.md`, CI, and before any change that could move behaviour |
| `dev/baselines.ps1` | Three lines: maps `-Check`/`-Record` to the Python spellings and runs `baselines.py`. | A Windows developer's habit; documented in `AGENTS.md` |
| `dev/baselines.sh` | The same three lines for POSIX shells. | The Linux CI job |
| `dev/request_shape.py` | Turns the captured request bodies into the shape-only artifact the baseline compares (model, sampling, tool names, role sequence). | `baselines.py` |

## Why Python, and why two wrappers

The gates have to run on both platforms, and a shell is exactly the thing that is not
portable: `baselines.ps1` alone meant the Linux CI could not run the gate that protects the
behaviour. The implementation is Python because it is present on both (the build already
needs it for the e2e fake server); the two three-line wrappers exist so the command a person
types is the one their shell understands, without two implementations to drift apart.

## Two ways a gate can lie, and how they are closed

Both happened during the layout split, and both looked like success:

- **A gate that walks a directory which no longer exists** opens nothing and prints
  `0 violations`. `check_deps.py` now counts what it opened and returns 2 when that is zero;
  `check_tests.py` walks the two real roots and would otherwise report `0 header(s)`.
- **An exception naming a file that no longer exists** silently stops checking the one edge it
  exists for. A stale exception is a violation now, so it fails instead of printing a line
  people learn to skip.

`check_tests.py` also reads `#include <projv/sdk.h>`: the installable header is named with
angle brackets, and a checker that only read quoted includes called it untested while fifteen
SDK tests used it.

## What these gates do NOT do

They check the **tree**, not a platform. Whether a platform actually works is shown by
building it and running `ctest` there — which is what the Windows and the WSL/Linux builds do;
the gates then make sure the tree itself has no hidden coupling (a module reaching across a
boundary, an include that resolves only by accident, a header nobody tests).

One caveat, stated rather than hidden: `baselines.py --check` needs both binaries, and the
Linux build skips the studio when SDL2 is absent — so the `view_model.json` artifact can only
be produced where the window builds.
