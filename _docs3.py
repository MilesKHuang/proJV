"""Docs: three layers are now real, so the three places that still say two get fixed.

Engine (the engine) <- Harness (its only door) <- SessionRuntime (the shell) <- the hosts.
"""
import io

def edit(path, pairs):
    raw = io.open(path, "rb").read().decode("utf-8", "surrogateescape")
    crlf = "\r\n" in raw
    text = raw.replace("\r\n", "\n")
    for a, b in pairs:
        if a not in text:
            raise SystemExit(f"not found in {path}:\n{a[:140]}")
        text = text.replace(a, b, 1)
    if crlf:
        text = text.replace("\n", "\r\n")
    io.open(path, "wb").write(text.encode("utf-8", "surrogateescape"))
    print("edited", path)

# --- sdk.md (en) ------------------------------------------------------------
edit("docs/en/dev-guide/sdk.md", [
    ("""`SessionRuntime` is the engine's assembly (factory, turn loop, events, cancellation,
persistence, tools, resources). `projv::Harness` is the SDK's assembly of the same
thing: it turns a `HarnessConfig` into what the engine takes, owns one turn queue per
instance, and maps the engine's events out to the SDK's.""",
     """Three layers, and the names say which is which: `Engine` runs a turn (factory, turn loop,
events, cancellation, persistence, tools, resources); `projv::Harness` is its only door --
it turns a `HarnessConfig` into what the engine takes, owns the one turn queue, and maps the
engine's events out; `SessionRuntime` is the **shell** an application builds on top (which
role prompt, `config.toml`, F3, the resident daily pane). proJV's own TUI, its window and its
`run` subcommand are three hosts of the same shell, which is why the shell is also the
worked example."""),
    ("""Two clauses are true in a narrower form than written, and both are deliberate: the TUI
keeps `approveTool()` (its dialog offers "always", which a yes/no callback cannot
express -- the callback is the seam, and one `awaitApproval` serves both), and
`SessionRuntime` was not split into "core" plus "app": the engine already was one
engine, and the design's own criterion -- *HarnessCore is the only engine* -- holds
literally, with the three front-ends and the SDK as four assemblies of it.""",
     """Two clauses are true in a narrower form than written, and both are deliberate. The TUI's
dialog keeps its own buttons: it answers through the shell's `approveTool()`, which parks the
question until a person clicks -- the engine's `onApprovalAnswer` is the seam underneath, and
one `awaitApproval` serves both. And the shell's surface is wider than the fifteen the plan
asked for: nine of its methods rebuild the value shapes the two front-ends already paint
(`AgentStatus`, `TodoData`, `bg_task::Snapshot`, `Message`). They return values, never engine
pointers, and they are what keeps two skins from inventing their own vocabulary."""),
])

# --- module-map (en) --------------------------------------------------------
edit("docs/en/dev-guide/module-map.md", [
    ("""- **Responsibility.** Let another program use the engine. Not a second engine: the
  same `SessionRuntime`, assembled from a `HarnessConfig` instead of a window. The
  judgement criterion is the module's whole design -- *there is one engine; the TUI,
  the studio and `projv::Harness` are three assemblies of it*.""",
     """- **Responsibility.** Let another program use the engine, and give proJV's own hosts the
  same door. Three layers, one engine: `Engine` (core/runtime) runs a turn; `Harness` is its
  only public door and owns the turn queue; `SessionRuntime` (the shell, also core/runtime)
  is what an application builds on -- role prompt, config.toml, F3/F4, the resident daily
  pane -- and owns one Harness. The TUI, the studio and `run` are three hosts of that shell."""),
])

# --- module-map (zh) --------------------------------------------------------
edit("docs/zh/dev-guide/module-map.md", [
    ("""- **职责。** 让另一个程序用上这个引擎。它不是第二个引擎：同一份
  `SessionRuntime`，只是从""",
     """- **职责。** 让另一个程序用上这个引擎，同时也给 proJV 自己的宿主同一扇门。三层，一个引擎：
  `Engine`（core/runtime）跑回合；`Harness` 是它唯一的公开门并拥有那条回合队列；
  `SessionRuntime`（壳，也在 core/runtime）是应用建在上面的东西——角色提示、config.toml、
  F3/F4、常驻 daily 面板——并持有一个 Harness。TUI、studio、`run` 是这层壳的三个宿主。
  它不是第二个引擎：同一份"""),
])
print("docs updated")
