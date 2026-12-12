"""The shell's event stream lost seq/turn/model/session: projv::Event did not carry them.

The JSONL stream is a documented contract (`run --jsonl`), and the baseline caught the
degradation: every event arrived without the fields that make a transcript readable. The
SDK event carries them now, and the shell maps them back.
"""
import io

def edit(path, pairs):
    raw = io.open(path, "rb").read().decode("utf-8", "surrogateescape")
    crlf = "\r\n" in raw
    text = raw.replace("\r\n", "\n")
    for a, b in pairs:
        if a not in text:
            raise SystemExit(f"not found in {path}:\n{a[:160]}")
        text = text.replace(a, b)
    if crlf:
        text = text.replace("\n", "\r\n")
    io.open(path, "wb").write(text.encode("utf-8", "surrogateescape"))
    print("edited", path)

# --- the SDK event gains the four fields a transcript prints -----------------
edit("include/projv/sdk.h", [
    ("""struct Event {
    EventKind kind = EventKind::Notice;""",
     """struct Event {
    EventKind kind = EventKind::Notice;
    // The four fields that make a stream readable, not just parseable: a monotonically
    // increasing sequence per session, which turn it belongs to, which session and model.
    // Without them a host's JSONL is a pile of unlabelled lines.
    int seq = 0;
    std::string turn;
    std::string session;
    std::string model;"""),
])

# --- the SDK fills them from the engine's event ------------------------------
edit("src/sdk/harness_session.cpp", [
    ("""        Event out;
        out.kind = toSdk(e.kind);""",
     """        Event out;
        out.kind = toSdk(e.kind);
        out.seq = e.seq;
        out.turn = e.turn;
        out.session = e.session;
        out.model = e.model;"""),
])

# --- the shell maps them back -----------------------------------------------
edit("src/core/runtime/session_runtime.cpp", [
    ("""        events::Event out(toEvents(e.kind), 0);""",
     """        events::Event out(toEvents(e.kind), e.seq);
        out.turn = e.turn;
        out.session = e.session;
        out.model = e.model;"""),
])
print("event fields restored")
