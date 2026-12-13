# Advanced: tools the host adds

Two things are being asked of the SDK here: **a tool table the host fills itself**, and **a tool
that reaches the model without a rebuild**. Both exist; this page is the route a tool takes and the
five places it can disappear.

## 1. The route, exactly

```
your function                         projv::CustomTool{name, description, parameters, run}
   │                                  or Harness::use(tool) mid-session (idle only)
   ▼
the tool table                        ToolRegistry: name -> {ToolDefinition, executor}
   │                                  engine_tools.cpp registers the builtins; you register yours
   ▼
the boundary                          ToolPaths: which roots a tool may write, and whether
   │                                  the turn is read-only (a role, a dispatch)
   ▼
visibility                            isToolAllowed(name): the prompt's `tools available:` line,
   │                                  or an auto tool (MCP names exist only at runtime)
   ▼
the request                           getFilteredToolDefinitions() -> the `tools` array
   │                                  plus the [CAPABILITIES] block that DESCRIBES them
   ▼
the model calls it                    execute(...) on the turn thread; your run() gets the raw
                                      JSON arguments and returns the text the model reads
```

Nothing else is involved: no plugin registry, no code loaded from disk except `pytool/` (which is
a python folder, not this path).

## 2. Turn a function you already have into a tool

You have this, and it works:

```cpp
std::string room_temperature() { return "21 C"; }
```

Give it a name the model can call, and one sentence that tells it *when*:

```cpp
projv::CustomTool tool;
tool.name        = "room_temperature";
tool.description = "Report the temperature of this machine's room. "
                   "Call it when the user asks how warm or cold it is.";
tool.run         = [](const std::string&) { return room_temperature(); };
cfg.customTools.push_back(tool);            // before the Harness is constructed
```

Three things, and only the middle one is easy to get wrong:

- `name` is what the model calls — letters, digits and `_`, no spaces.
- `description` is how the model decides. "Returns the temperature" gets guessed instead of
  called; "call it when the user asks how warm it is" gets called.
- `run` takes the arguments as JSON text and returns a string — that string is the tool result the
  model reads, so write it the way you would answer a person.

A tool that needs arguments adds `tool.parameters` (name, type, description, required) and parses
its JSON inside `run`; `example/03_tool.cpp` is that version, runnable.

Two rules that are not obvious:

- **`run` gets raw JSON**, not a parsed struct — parse what you declared, ignore the rest. What you
  return is what the model reads, so write it like an answer, not a log.
- **`use()` is idle-only on purpose.** The table is read by the turn thread without a lock; adding a
  tool mid-turn would race it. It refuses and says why rather than corrupting the request.

## 3. The five places a tool disappears

| Symptom | Check, in this order |
|---|---|
| the model never sees it | the **dial**: `BuiltinTools::None`/`ReadOnly` also gate *your* custom tools? (custom tools always register; the dial gates the builtins) |
| registered, not in the request | **the allowlist**: a role prompt with a `tools available:` line excludes everything not named there; `Harness` sets no such line, so nothing is filtered |
| in the table, absent from the map | the **capability block** is rebuilt per turn from the registry — if you added the tool while a turn was running, it appears on the NEXT turn |
| the model calls it and gets "Unknown tool" | **name mismatch**: the schema's `name` and the registered name must be identical (MCP uses `mcp__<server>__<tool>`) |
| it runs but cannot write | **the boundary**: `ToolPaths` refused the path; the result starts with `__WORKSPACE_VIOLATION__` and lists the roots |

For a squad worker there is a sixth: **path A vs B** — with `setChildTools` the worker's table is
rebuilt at its own boundary and your custom tools are NOT inherited; without it the caller's table
is forwarded ([advanced/squad_engine](squad_engine.md) §3).

## 4. What the model is told, and why it matters

A tool is only useful if the model knows *when* to call it, so two texts matter more than the code:

- `description` — one sentence on what it does and when to prefer it. "Returns the time" invites the
  model to guess instead.
- each `parameters[].description` — the model reads these as the contract; `required` is enforced by
  nobody but the model, so say it in words too.

`tests/sdk/tools_goal.cpp` pins that a host tool reaches the model and its result comes back; the
builtin dial is pinned by the same file and by `test_capabilities`.

## 5. The three routes compared

| Route | Where it lives | Cost to add | Inherited by a squad worker |
|---|---|---|---|
| `CustomTool` (host) | your program | 6 lines, no rebuild | path B only |
| `pytool/<name>/` | `projv_files/`, a folder with `tool.json` + `main.py` | no rebuild, no C++ | rebuilt at the worker's boundary (path A) |
| MCP server | `projv_files/mcp.json`, an external process | no rebuild, one JSON entry | as a table entry, same rule |

All three end in the same registry and the same visibility rules, which is why one symptom table
covers them.
