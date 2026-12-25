// demo: who may run a command -- three answers, one lambda.
//
// The engine had two answers (yes/no) and kept "always allow" beside them as a button.
// Now the answer IS the policy: Always remembers this exact command, so the second
// identical command never reaches the callback again. Under ApprovalMode::Strict the
// engine refuses to remember (that mode exists to remember nothing).
//
//   build/examples/Release/approve            # no key: a scripted model asks twice
//   build/examples/Release/approve sk-...     # same program, real API
#include <projv/sdk.h>

#include <cstdio>
#include <string>

int main(int argc, char** argv) {
    projv::HarnessConfig cfg = projv::demoConfig(".", argc > 1 ? argv[1] : "");
    cfg.approvalMode = projv::ApprovalMode::Balanced;
    if (argc <= 1) {
        // Without a key there is no model to decide anything, so the demo speaks for it:
        // ask for the same destructive command twice, then stop.
        cfg.testResponder = [](const std::vector<projv::TestMessage>& msgs) {
            size_t round = 0;
            for (const auto& m : msgs)
                if (m.role == "assistant") ++round;
            projv::TestReply r;
            r.text = round < 2 ? "deleting it" : "done";
            if (round < 2) r.calls.push_back({"exec_shell", R"({"command":"del /q a.txt"})"});
            return r;
        };
    }
    projv::Harness h(cfg);

    h.onApprovalAnswer = [](const projv::ApprovalRequest& r) {
        std::printf("   [ask] %s\n", r.command.c_str());
        return projv::ApprovalAnswer::Always; // Once = this time, Deny = never
    };
    h.ask("delete a.txt twice");
    for (const std::string& cmd : h.grants())
        std::printf("   remember: %s\n", cmd.c_str());
}
