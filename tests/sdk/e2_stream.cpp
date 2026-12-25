// E2 -- the stream, the approval callback, and the queue (design 5).
//
//   h.onEvent     what the turn is doing, as it does it
//   h.onApproval  who answers "may this command run" (called on the turn thread)
//   submitAsync   hand over three lines and wait
//
// Three things are proven: a tool really ran (the file appears, then disappears), a
// destructive command asks only in the two stricter modes, and three queued lines run
// one after another. The fake returns tool CALLS, not just text -- a text-only fake can
// never reach the approval path, which is the whole point of this file.
#include "support.h"

namespace {

// round 1 writes the file, round 2 deletes it, round 3 reports.
projv::TestReply scripted(const std::vector<projv::TestMessage>& msgs, const std::string& file) {
    const size_t round = ex::rounds(msgs);
    projv::TestReply r;
    if (round == 0)
        r.calls.push_back({"write_file", "{\"path\":" + ex::json(file) + ",\"content\":\"x\"}"});
    else if (round == 1)
        r.calls.push_back(
            {"exec_shell", "{\"command\":" + ex::json(ex::deleteCommand(file)) + "}"});
    else
        r.text = "done";
    return r;
}

} // namespace

int main(int argc, char** argv) {
    ex::Checks t;
    const auto ws = ex::tmpDir("projv_e2_stream");
    const std::string file = (ws / "a.txt").string();
    auto fake = [&file](const std::vector<projv::TestMessage>& m) { return scripted(m, file); };

    // 1+2: the stream, both tool calls, and the whole answer at the end.
    {
        projv::HarnessConfig cfg = ex::config(ws, argc, argv, fake);
        cfg.stream = true;
        cfg.approvalMode = projv::ApprovalMode::Balanced;
        int deltas = 0, calls = 0, approvals = 0;
        projv::Harness h(cfg);
        if (!h.ok()) return std::printf("FAIL  e2: %s\n", h.error().c_str()), 1;
        h.onEvent = [&](const projv::Event& e) {
            deltas += e.kind == projv::EventKind::TextDelta;
            calls += e.kind == projv::EventKind::ToolCall;
        };
        h.onApproval = [&approvals](const projv::ApprovalRequest&) {
            ++approvals;
            return true;
        };
        t.check(!h.ask("write a file then delete it").empty(), "ask() returns the whole text");
        if (argc == 1) {
            t.check(deltas > 0, "stream=true delivered TextDelta events");
            t.check(calls >= 2, "both tool calls arrived as ToolCall events");
            t.check(approvals >= 1, "the delete asked first (Balanced)");
            std::error_code ec;
            t.check(!std::filesystem::exists(file, ec), "the file was written, then deleted");
        }
    }

    // 3: the same request in the three modes. Loose refuses only the red line.
    if (argc == 1)
        for (auto mode : {projv::ApprovalMode::Loose, projv::ApprovalMode::Balanced,
                          projv::ApprovalMode::Strict}) {
            projv::HarnessConfig cfg = ex::config(ws, argc, argv, fake);
            cfg.approvalMode = mode;
            int approvals = 0;
            projv::Harness h(cfg);
            h.onApproval = [&approvals](const projv::ApprovalRequest&) {
                ++approvals;
                return true;
            };
            h.ask("delete it again");
            const bool loose = mode == projv::ApprovalMode::Loose;
            t.check(loose ? approvals == 0 : approvals >= 1,
                    loose ? "Loose: a plain delete does not ask"
                          : "Balanced/Strict: the delete asks first");
        }

    // 4: three lines queued behind one another, drained in order.
    {
        projv::HarnessConfig cfg =
            ex::config(ws, argc, argv, [](const std::vector<projv::TestMessage>&) {
                return projv::TestReply("queued line done");
            });
        int turns = 0;
        projv::Harness h(cfg);
        h.onEvent = [&turns](const projv::Event& e) {
            turns += e.kind == projv::EventKind::TurnEnd;
        };
        h.submitAsync("first");
        h.submitAsync("second");
        h.submitAsync("third");
        t.check(h.isBusy() || h.pendingCount() > 0, "submitAsync queued while a turn ran");
        h.waitIdle();
        t.check(h.pendingCount() == 0, "the queue drained");
        t.check(turns == 3, "all three lines ran as their own turn");
    }

    std::error_code ec;
    std::filesystem::remove_all(ws, ec);
    return t.exitCode("e2");
}
