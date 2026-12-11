# Contributing to proJV

[简体中文](CONTRIBUTING_zh.md) | **English**

Thanks for taking a look. This file is a signpost, not a manual: the detail
lives in the dev guide.

## Before you start

1. Read [docs/en/dev-guide/README.md](docs/en/dev-guide/README.md) -- request
   path, build commands, code conventions (threading, cancellation, error
   format, test seams).
2. Skim [module-map.md](docs/en/dev-guide/module-map.md) to find the module your
   change belongs to.
3. Find your change in [recipes.md](docs/en/dev-guide/recipes.md) -- it lists the
   files to touch, in order.

## Build and test

```bash
cmake -B build -DCMAKE_BUILD_TYPE=Release
cmake --build build --config Release
ctest --test-dir build -C Release --output-on-failure
```

Windows: run it from an x64 Native Tools prompt (Visual Studio 2019+).
Linux: `sudo apt-get install -y libcurl4-openssl-dev libsdl2-dev` first.

A PR is only mergeable when the whole suite passes. The tests are five executables
by module, each with a ctest label:

```bash
ctest --test-dir build -C Release                 # everything
ctest --test-dir build -C Release -L engine       # one module (engine|tools|client|view|studio)
```

New behaviour needs a new test, filed in the matching list in
`tests/CMakeLists.txt` (`ENGINE_TESTS`, `TOOLS_TESTS`, `CLIENT_TESTS`, `VIEW_TESTS`,
`STUDIO_TESTS`) -- they are not globs. A bug fix needs a test that fails before it.
`docs/en/dev-guide/test-map.md` says which target covers what. That map is generated:
run `python scripts/dev/gen_test_map.py` after touching a list, and `--check` to see
whether it is stale.

The SDK has its own two folders. `tests/sdk/` is the acceptance -- a sixth label, `sdk`:
six goal files that assert, exit non-zero on failure and need no API key.
`examples/` is the demo set a reader copies from: no assertions, five to twenty lines
each (`docs/en/dev-guide/sdk.md`).

```bash
cmake --build build --config Release --target projv_demos   # the demos
ctest --test-dir build -C Release -L sdk                    # the acceptance
```

Three checks a compiler cannot do, also part of a mergeable PR:

```bash
python scripts/dev/check_deps.py       # which module may include which
python scripts/dev/check_tests.py      # a new header must be included by a test
python scripts/dev/check_includes.py   # every quoted include resolves
```

CI runs all three after `ctest`, and `scripts/dev/baselines.ps1 -Check` compares the
event stream, the view model and the test counts when a change claims to be
behaviour-neutral.

## Branches and commits

- Branch from `main`: `feat/<short-slug>`, `fix/<short-slug>`,
  `docs/<short-slug>`.
- Commit subjects follow `type(scope): summary` -- `feat(tools)`, `fix(squad)`,
  `docs:`, `build:`, `chore(tests)`.
- In the body, say **why** and list the files that changed shape (new config
  keys, new tools, new seams). Reviewers read the body, not the diff.

## Pull requests

Checklist in [.github/PULL_REQUEST_TEMPLATE.md](.github/PULL_REQUEST_TEMPLATE.md):

- tests pass locally;
- new or changed behaviour is covered by a test;
- **docs updated in both languages** -- `docs/en/` and `docs/zh/` are mirrors,
  same file names; `README.md` and `README_zh.md` likewise;
- no secrets: never commit `config.toml`, `projv_files/sessions/`, API keys or
  logs.

## Things that will be declined

- Turning the single process runner into a pool, or dropping its lock. It is
  serial on purpose (see `src/platform/process/iprocess_runner.h`).
- A plugin registry, a package manager, or anything the binary loads as code. MCP
  servers are none of those: they are external processes declared in
  `projv_files/mcp.json` and spoken to over stdio.
- Hardcoding colours outside the theme system. A front-end reads `ThemeColors`
  (`src/view/theme_colors.h`) or the theme JSON in `projv_files/theme/`, and owns its
  own conversion; a new visual element needs a theme field, never a literal RGB.
- Adding or editing a directory in `external/` without a row in AGENTS.md's
  "Vendored dependencies" table. Vendored code is read-only: fixes go upstream.
- A squad that deletes code it decided was dead. Dead code is reported, never
  removed. (squads may write files inside the tool roots -- workspace and
  `projv_files` -- but must report what they changed; `projv_files/sessions` and
  `projv_files/logs` stay read-only for everyone.)
- Re-adding a tool inventory to `prompts/*.md`, or any prompt text that spells the
  allowlist trigger literally. The per-turn capability map is the only list of
  tools the model reads (`src/core/context/context_assembler.cpp`).
- `docs/archive/` is gitignored design notes: never commit it (no `git add -f`,
  no `!` exception) and never link it from a committed file (`README*`, code
  comments, release notes, CMake comments). Rationale that must be public goes
  to `docs/en/` + `docs/zh/`.

## Reporting bugs

Use the issue template; include the proJV version (status bar / `/help`), OS and
terminal, model name, steps to reproduce and the relevant slice of
`projv_files/logs`. Scrub your API key.

