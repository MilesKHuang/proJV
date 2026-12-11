// The harness's session-face methods: sessions, approval grants, the state snapshot and
// background tasks (design 02, 3.3/3.5/3.6/3.7).
//
// The engine already produces all of this; the point of the file is WHO OWNS THE
// CONTRACT. A host should not have to know that sessions come from a directory scan, or
// that tokens are two atomics, or that a finished task needs a per-frame wake-up call.
//
//   sessions()/openSession()/canUndo()  <- listSessions / useSessionFile / snapshotsAvailable
//   grants()/clearGrants()              <- Agent's grant table (exact command text)
//   state()                             <- status() + phase() + two token counters + TODO/wish
//   tasks()                             <- taskSnapshots()
//
// Everything here is a value: nothing hands out a reference into the engine, so a host
// that keeps a snapshot cannot be broken by a turn that runs while it draws.
#include "sdk/harness_impl.h"

#include "core/agent/agent.h"
#include "core/context/todo.h"
#include "core/store/session_info.h"
#include "core/runtime/task_registry.h"

#include <algorithm>
#include <fstream>
#include <iterator>

namespace projv {

namespace {

// The one place that turns the engine's live state into the flat snapshot a host paints.
// Called on the thread that owns the turn (and once at the end of it), never concurrently
// with itself: every field it reads is either an atomic or guarded inside the engine.
HarnessState snapshotOf(SessionRuntime& rt) {
    HarnessState s;
    if (!rt.agent()) return s;
    const AgentStatus st = rt.status();
    s.phase = "idle";
    switch (rt.phase()) {
    case AgentPhase::Streaming:
        s.phase = "streaming";
        break;
    case AgentPhase::ExecutingTools:
        s.phase = "executing_tools";
        break;
    case AgentPhase::AwaitApproval:
        s.phase = "await_approval";
        break;
    case AgentPhase::Error:
        s.phase = "error";
        break;
    case AgentPhase::Idle:
    default:
        break;
    }
    s.activity = st.statusMessage;
    s.promptTokens = rt.promptTokens();
    s.completionTokens = rt.completionTokens();
    s.busy = rt.isBusy();
    const TodoData todo = rt.copyTodoData();
    // "Open" counts [ ] and [*]: what a checklist still owes, which is the number a
    // status line shows. `todoTotal` is the list's size, so a host can draw 3/7.
    size_t first = 0;
    while (first != std::string::npos && first < todo.pendingTodo.size()) {
        const size_t nl = todo.pendingTodo.find('\n', first);
        const std::string line = todo.pendingTodo.substr(
            first, nl == std::string::npos ? std::string::npos : nl - first);
        if (line.find("- [ ]") != std::string::npos || line.find("- [*]") != std::string::npos)
            ++s.todoOpen;
        if (line.find("- [") != std::string::npos) ++s.todoTotal;
        if (nl == std::string::npos) break;
        first = nl + 1;
    }
    s.wishActive = rt.agent()->wishSnapshot().active;
    return s;
}

} // namespace

std::vector<SessionEntry> Harness::sessions() const {
    std::vector<SessionEntry> out;
    if (!impl_->ok) return out;
    // A harness that does not persist has no sessions of its own, even when the directory
    // it was pointed at holds somebody else's: listing those would invite a host to open a
    // database this session never wrote.
    if (!impl_->cfg.persistToDisk) return out;
    for (const SessionInfo& info : impl_->rt.listSessions())
        out.push_back(SessionEntry{info.path, info.title, info.updatedAt});
    return out;
}

bool Harness::openSession(const std::string& dbPath) {
    if (!impl_->ok || dbPath.empty()) return false;
    if (!impl_->cfg.persistToDisk) {
        impl_->askError = "openSession needs persistToDisk = true";
        return false;
    }
    return impl_->rt.useSessionFile(dbPath);
}

bool Harness::canUndo() const { return impl_->ok && impl_->rt.snapshotsAvailable(); }

int Harness::turns() const {
    std::lock_guard<std::mutex> lk(impl_->mutex);
    return impl_->turnsDone;
}

std::vector<std::string> Harness::grants() const {
    if (!impl_->ok || !impl_->rt.agent()) return {};
    return impl_->rt.agent()->grants();
}

void Harness::clearGrants() {
    if (!impl_->ok || !impl_->rt.agent()) return;
    impl_->rt.agent()->clearGrants();
    // The file, when the host asked for one, is the record -- so clearing must empty it
    // too, or the next start would bring every grant back.
    if (!impl_->cfg.rememberGrantsIn.empty()) {
        std::error_code ec;
        std::filesystem::remove(impl_->cfg.rememberGrantsIn, ec);
    }
}

HarnessState Harness::state() const { return snapshotOf(impl_->rt); }

std::vector<TaskState> Harness::tasks() const {
    std::vector<TaskState> out;
    if (!impl_->ok) return out;
    for (const bg_task::Snapshot& s : impl_->rt.taskSnapshots()) {
        TaskState t;
        t.id = s.id;
        t.state = bg_task::stateLabel(s.state);
        t.exitCode = s.exitCode;
        t.hasExit = s.exitCode >= 0;
        t.bytes = static_cast<int>(s.outputBytes);
        t.command = s.command;
        out.push_back(std::move(t));
    }
    return out;
}

std::vector<std::string> readGrantFile(const std::string& path) {
    std::vector<std::string> out;
    if (path.empty()) return out;
    std::ifstream in(path);
    if (!in) return out;
    std::string line;
    while (std::getline(in, line)) {
        while (!line.empty() && (line.back() == '\r' || line.back() == ' ')) line.pop_back();
        if (!line.empty()) out.push_back(line);
    }
    return out;
}

void appendGrantFile(const std::string& path, const std::string& command) {
    if (path.empty() || command.empty()) return;
    std::error_code ec;
    const std::filesystem::path p(path);
    if (p.has_parent_path()) std::filesystem::create_directories(p.parent_path(), ec);
    std::ofstream out(path, std::ios::app | std::ios::binary);
    if (!out) return;
    out << command << '\n';
}

} // namespace projv
