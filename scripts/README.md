# scripts/ — the things you run; `ci/` — the things CI runs

Two folders, two promises. **`scripts/` is for a person**: check your machine, build, package,
regenerate a document. **`ci/` is for a gate**: rules the repository must keep, run by CI and almost
never by hand.

## `scripts/` — for you

| File | What it does |
|---|---|
| `doctor.py` | looks at this machine and compares it with what the build needs — one line per item, with the fix. Run it first; it changes nothing. `--tests` adds what only the suite needs |
| `clean_and_build.bat` / `.sh` | configure → build → `ctest` → `cpack`, from an empty `build/`. The one command a contributor needs |
| `gen_test_map.py` (+ `test_map_zh.py`) | regenerates `docs/<lang>/08_test_map.md`; `--check` fails when it is stale. `test_map_zh.py` holds the Chinese one-liners — edit that, not the page |
| `baselines.ps1` / `.sh` | three lines each: map `-Check`/`-Record` to `tests/baseline/run.py` |

## `ci/` — for the gate

| File | What it protects | Who can observe it |
|---|---|---|
| `check_deps.py` | the engine does not depend on a front-end, so `projv::sdk` links without one and the engine's tests build without either UI | a consumer of the library; anybody whose TUI build breaks while the tests still pass |
| `check_includes.py` | every quoted include resolves — a header found only by accident on one platform is caught here rather than on somebody else's machine | the next person to build on another platform |

Both print `file:line`, and both refuse to be green when they scanned nothing (an empty scan is how
a gate lies).

## What is deliberately NOT here

- **A rule that every header must have a test.** It was a proxy for "somebody thought about it",
  it grandfathered twelve files, and it once reported `0 header(s)` — a green light from a scan that
  opened nothing. Deleted with its allow-list (`tests/unit/NO_TEST.md`). Whether a header needs a
  test is a review question, not a script's.
- **The behaviour baselines.** They are a test, and they live with their data: `tests/baseline/`
  holds `run.py`, `request_shape.py` and the four expected files. One folder, one idea.
- **Anything the build already proves.** If the compiler catches it on every platform we build on,
  a script repeating it is a second place to keep true.
