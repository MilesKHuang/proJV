// ask(): one conversation turn, and the text it produced (design "SDK", 3.1/W1).
//
// The difference between ask() and submit() is not convenience, it is what parses
// what. submit() IS the slash-command interpreter: "/compress", "/<squad> <topic>",
// "@image" markers, the quick commands. Everything the app offers enters there, and
// it has to, because one entry point is what keeps the TUI and the headless `run`
// agreeing. A library user typing "Hello proJV" -- or "/usr/bin is missing, why?" --
// is asking a question, not invoking proJV's command language, so ask() goes
// straight to the turn. activate() in the SDK is the opposite door: it builds a
// canonical command line out of structured values and hands it to submit(), so there
// is still exactly one parser (3.5).
//
// The answer is collected from the stream instead of read back out of the database,
// because the database is optional (persistToDisk = false) and the turn may run
// several rounds: the prose before a tool call and the prose after it are both the
// model's answer to this request, so both are kept, in order.
#include "core/runtime/session_runtime.h"

#include "common/debug_log.h"

#include <utility>

std::string SessionRuntime::ask(const std::string& text, std::vector<ImageAttachment> images) {
    askError_.clear();
    if (!agent_) {
        askError_ = "no agent: initialize() has not run";
        return {};
    }
    if (text.empty() && images.empty()) {
        askError_ = "empty request";
        return {};
    }
    // One turn at a time, like run(): a second caller would have to interleave two
    // conversations through one Agent. The caller decides whether to queue.
    if (busy_.load()) {
        askError_ = "a turn is already running";
        return {};
    }

    // The same lazy-create submit() does, so the first question of a persistent
    // session opens its database instead of running unsaved.
    if (agent_->ensureStorage) agent_->ensureStorage();

    answer_.clear();
    captureAnswer_ = true;
    pendingTurn_ = PendingTurn{text, std::move(images)};
    run();
    captureAnswer_ = false;
    // Consumed by doWork() unless run() refused the slot; leaving it behind would
    // make the NEXT turn ask this question a second time.
    pendingTurn_.reset();

    std::string out = std::move(answer_);
    answer_.clear();
    if (agent_->turnFailed()) {
        askError_ = agent_->turnError();
        if (askError_.empty()) askError_ = "the turn failed";
    } else if (out.empty()) {
        askError_ = "the turn produced no assistant text";
    }
    debugLogf("[ask] %zu char(s) in, %zu char(s) out%s", text.size(), out.size(),
              askError_.empty() ? "" : " (no answer)");
    return out;
}
