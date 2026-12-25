// The one-way mappings between the engine's types and the SDK's, plus the two
// process-wide pieces (the platform singleton and the log sink).
//
// One direction only: nothing here reads an SDK type back into the engine except the
// config structs, which are inputs by definition. That is what keeps projv::Event and
// events::Event from having to agree by hand in two places.
#include "sdk/harness_impl.h"

#include "common/debug_log.h"
#include "core/store/config.h"
#include "platform/app/log_files.h"
#include "platform/process/isystem_util.h"

#include "platform/fs_compat.h"

namespace projv {

void ensurePlatform() {
    static std::once_flag once;
    std::call_once(once, [] {
        try {
            (void)SystemUtil::Instance();
        } catch (...) {
            SystemUtil::Init(CreateSystemUtil());
        }
    });
}

::ApprovalMode toEngine(ApprovalMode m) {
    switch (m) {
    case ApprovalMode::Strict:
        return ::ApprovalMode::Strict;
    case ApprovalMode::Loose:
        return ::ApprovalMode::Loose;
    case ApprovalMode::Balanced:
    default:
        return ::ApprovalMode::Balanced;
    }
}

::ApprovalAnswer toEngine(ApprovalAnswer a) {
    switch (a) {
    case ApprovalAnswer::Deny:
        return ::ApprovalAnswer::Deny;
    case ApprovalAnswer::Always:
        return ::ApprovalAnswer::Always;
    case ApprovalAnswer::Once:
    default:
        return ::ApprovalAnswer::Once;
    }
}

Engine::BuiltinTools toEngine(BuiltinTools b) {
    switch (b) {
    case BuiltinTools::None:
        return Engine::BuiltinTools::None;
    case BuiltinTools::ReadOnly:
        return Engine::BuiltinTools::ReadOnly;
    case BuiltinTools::NoShell:
        return Engine::BuiltinTools::NoShell;
    case BuiltinTools::All:
    default:
        return Engine::BuiltinTools::All;
    }
}

ToolParameter toEngine(const ToolParam& p) {
    ToolParameter out;
    out.name = p.name;
    out.type = p.type.empty() ? std::string("string") : p.type;
    out.description = p.description;
    out.required = p.required;
    return out;
}

Agent::ScriptedReply toEngine(const TestReply& r) {
    Agent::ScriptedReply out;
    out.text = r.text;
    for (const ScriptedCall& c : r.calls) {
        ToolCall call;
        call.id = "sdk_" + c.name;
        call.name = c.name;
        call.arguments = c.arguments.empty() ? std::string("{}") : c.arguments;
        call.valid = true;
        out.calls.push_back(std::move(call));
    }
    return out;
}

std::vector<TestMessage> toSdk(const std::vector<Message>& msgs) {
    std::vector<TestMessage> out;
    out.reserve(msgs.size());
    for (const Message& m : msgs)
        out.push_back(TestMessage{m.role, m.content});
    return out;
}

EventKind toSdk(events::Kind k) {
    using K = events::Kind;
    switch (k) {
    case K::TurnStart:
        return EventKind::TurnStart;
    case K::TurnEnd:
        return EventKind::TurnEnd;
    case K::TextDelta:
        return EventKind::TextDelta;
    case K::ThinkingDelta:
        return EventKind::ThinkingDelta;
    case K::ToolCall:
        return EventKind::ToolCall;
    case K::ToolResult:
        return EventKind::ToolResult;
    case K::Diff:
        return EventKind::Diff;
    case K::Notice:
        return EventKind::Notice;
    case K::Phase:
        return EventKind::Phase;
    case K::Usage:
        return EventKind::Usage;
    case K::Error:
        return EventKind::Error;
    case K::Task:
        return EventKind::Task;
    case K::SquadEvent:
        return EventKind::SquadEvent;
    default:
        return EventKind::Notice;
    }
}

void initLogging(const Logging& logging) {
    static std::once_flag once;
    std::call_once(once, [&logging] {
        // A library's stderr is the host's stderr: loguru never writes to it from here,
        // whatever level the sink is opened at.
        loguru::g_stderr_verbosity = loguru::Verbosity_OFF;
        if (logging.kind != Logging::Kind::File || logging.path.empty()) return;
        loguru::g_colorlogtostderr = false;
        const std::string dir = fs::path(logging.path).parent_path().string();
        if (!dir.empty()) {
            std::error_code ec;
            fs::create_directories(dir, ec);
            if (!ec) log_files::pruneOldLogs(dir, 7);
        }
        const loguru::Verbosity level =
            logging.debug ? loguru::Verbosity_MAX : loguru::Verbosity_WARNING;
        loguru::add_file(logging.path.c_str(), loguru::Append, level);
        debugLogInfof("[sdk] log file: %s", logging.path.c_str());
    });
}

HarnessConfig demoConfig(const std::string& workspace, const std::string& apiKey) {
    HarnessConfig cfg;
    cfg.workspace = workspace.empty() ? std::string(".") : workspace;
    cfg.apiKey = apiKey;
    // Nothing to write, nothing to undo, nothing logged: an example must not leave a
    // database or a log file in somebody's working copy.
    cfg.persistToDisk = false;
    cfg.snapshots = false;
    cfg.logging.kind = Logging::Kind::None;
    // The directories stay at their default (the projv_files next to the exe), so the
    // role prompt, the installed squads and the skills behave exactly as in the app.
    if (apiKey.empty()) {
        cfg.testResponder = [](const std::vector<TestMessage>& msgs) {
            std::string last;
            for (const TestMessage& m : msgs)
                if (m.role == "user") last = m.content;
            return TestReply("(no API key: this is the built-in canned answer)\n"
                             "You asked: " +
                             last);
        };
    }
    return cfg;
}

HarnessDirectories projvFilesExample(std::string root) {
    HarnessDirectories d;
    if (root.empty()) return d;
    d.root = root;
    const fs::path base(root);
    d.prompts_dir = (base / "prompts").string();
    d.squads_dir = (base / "squads").string();
    d.skills_dir = (base / "skills").string();
    d.pytool_dir = (base / "pytool").string();
    d.sessions_dir = (base / "sessions").string();
    d.mcp_file = (base / "mcp.json").string();
    d.memory_file = (base / "memory.md").string();
    return d;
}

bool HarnessConfig::loadFromFile(const std::string& path) {
    AppConfig file;
    if (!loadTomlConfig(file, path)) return false;
    // The file first, the code after: everything this struct carries is overwritten
    // here, and any field the caller assigns afterwards wins (design 6.2).
    apiKey = file.apiKey;
    model = file.model;
    baseUrl = file.baseUrl;
    maxTokens = file.maxTokens;
    temperature = file.temperature;
    reasoningEffort = file.reasoningEffort;
    contextWindow = file.contextWindow;
    cppCompilerPath = file.cppCompilerPath;
    pythonPath = file.pythonPath;
    clangFormatPath = file.clangFormatPath;
    return true;
}

} // namespace projv
