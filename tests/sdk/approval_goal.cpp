// goal: the three-state approval (design 02, 3.3).
//
//   Deny   -- the command does not run, the model is told
//   Once   -- it runs this time; the same command asks again next time
//   Always -- it runs and the exact command text is remembered, so the second identical
//             command never reaches the callback; Strict refuses to remember
//
// The shell command is deliberately identical twice: that is the only way to prove the
// memory exists.
#include "support.h"

#include <fstream>
#include <string>

namespace {

// A model that asks for the same command twice, then stops.
projv::TestReply twice(const std::vector<projv::TestMessage>& msgs, const std::string& cmd) {
    projv::TestReply r;
    const size_t round = ex::rounds(msgs);
    if (round < 2) {
        r.text = "running it";
        r.calls.push_back({"exec_shell", std::string("{\"command\":") + ex::json(cmd) + "}"});
    } else {
        r.text = "done";
    }
    return r;
}

} // namespace

int main(int argc, char** argv) {
    ex::Checks c;
    const std::filesystem::path ws = ex::tmpDir("projv_approval_goal");
    // A command the policy classifies as Ask under Balanced: deleting a file. It must be
    // the SAME text every time -- "remembered" means "this exact line never asks again".
    const std::string victim = (ws / "victim.txt").string();
    {
        std::ofstream f(victim);
        f << "x\n";
    }
    const std::string cmd = "del /q " + ex::json(victim);

    // --- Always: asked once, then never again ---------------------------------
    {
        projv::HarnessConfig cfg = ex::config(ws, argc, argv,
                                              [cmd](const auto& m) { return twice(m, cmd); });
        cfg.approvalMode = projv::ApprovalMode::Balanced;
        projv::Harness h(cfg);
        int asked = 0;
        h.onApprovalAnswer = [&asked](const projv::ApprovalRequest&) {
            ++asked;
            return projv::ApprovalAnswer::Always;
        };
        h.ask("run it twice");
        c.check(asked == 1, "\"Always\" was asked once, not twice");
        c.check(h.grants().size() == 1, "the command is remembered");
        if (!h.grants().empty()) c.check(h.grants().front() == cmd, "remembered by exact text");
    }

    // --- Once: the identical command asks again -------------------------------
    {
        projv::HarnessConfig cfg = ex::config(ws, argc, argv,
                                              [cmd](const auto& m) { return twice(m, cmd); });
        cfg.approvalMode = projv::ApprovalMode::Balanced;
        projv::Harness h(cfg);
        int asked = 0;
        h.onApprovalAnswer = [&asked](const projv::ApprovalRequest&) {
            ++asked;
            return projv::ApprovalAnswer::Once;
        };
        h.ask("run it twice");
        c.check(asked == 2, "\"Once\" is not remembered: the second call asks again");
        c.check(h.grants().empty(), "and nothing is on the grant list");
    }

    // --- Strict refuses to remember -------------------------------------------
    {
        projv::HarnessConfig cfg = ex::config(ws, argc, argv,
                                              [cmd](const auto& m) { return twice(m, cmd); });
        cfg.approvalMode = projv::ApprovalMode::Strict;
        projv::Harness h(cfg);
        int asked = 0;
        h.onApprovalAnswer = [&asked](const projv::ApprovalRequest&) {
            ++asked;
            return projv::ApprovalAnswer::Always; // refused by the mode
        };
        h.ask("run it twice");
        c.check(asked == 2, "Strict asks every time, even after Always");
        c.check(h.grants().empty(), "Strict remembers nothing");
    }

    // --- Deny: the command does not run ---------------------------------------
    {
        const std::string keep = (ws / "must_survive.txt").string();
        {
            std::ofstream f(keep);
            f << "still here\n";
        }
        projv::HarnessConfig cfg = ex::config(ws, argc, argv, [keep](const auto& msgs) {
            projv::TestReply r;
            if (ex::rounds(msgs) < 1) {
                r.text = "trying to delete it";
                r.calls.push_back({"exec_shell", std::string("{\"command\":") +
                                                     ex::json("del /q " + ex::json(keep)) + "}"});
            } else {
                r.text = "understood";
            }
            return r;
        });
        cfg.approvalMode = projv::ApprovalMode::Balanced;
        projv::Harness h(cfg);
        int asked = 0;
        h.onApprovalAnswer = [&asked](const projv::ApprovalRequest&) {
            ++asked;
            return projv::ApprovalAnswer::Deny;
        };
        h.ask("delete it");
        c.check(asked == 1, "the destructive command asked");
        c.check(std::filesystem::exists(keep), "a denied command did not run");
    }
    return c.exitCode("approval_goal");
}
