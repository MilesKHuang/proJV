// approve -- who may run a destructive command. One lambda answers, and it can be a
// dialog in your own UI: the turn waits until it returns.
//
// `demo` runs it in Balanced mode, so a delete asks; the callback prints what it was
// asked and says yes.
#include <projv/sdk.h>

#include <cstdio>

int main(int argc, char** argv) {
    projv::HarnessConfig cfg = projv::demoConfig(".", argc > 1 ? argv[1] : "");
    cfg.approvalMode = projv::ApprovalMode::Balanced;

    projv::Harness h(cfg);
    h.onApproval = [](const projv::ApprovalRequest& req) {
        std::printf("\n[approval] %s\n  -> yes\n", req.command.c_str());
        return true;  // false here would refuse it and the tool result says so
    };
    std::printf("%s\n", h.ask("Create a.txt with the word hi, then delete it.").c_str());
}
