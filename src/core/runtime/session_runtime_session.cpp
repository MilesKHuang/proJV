// Session lifecycle and configuration: new chat, switching, prompts, model list.
#include "core/runtime/session_runtime.h"
#include "core/tool/pytool_cache.h"
#include "core/store/config.h"
#include "core/context/context_assembler.h"
#include "core/context/image_input.h"
#include "core/context/prompts.h"
#include "core/context/project_context.h"
#include "core/runtime/squad_trigger.h"
#include "core/store/snapshot.h"
#include "platform/app/terminal_status.h"
#include "common/json_utils.h"
#include "common/debug_log.h"
#include <algorithm>
#include <chrono>
#include <cstdio>
#include <cstdlib>
#include <ctime>
#include <filesystem>
#include <utility>
#include "platform/app/paths.h"
namespace fs = std::filesystem;

void SessionRuntime::newChat() {
    // Guarded against a running turn: reinitConversation() cancels the agent and
    // closes the database, so doing it under a live worker loses the conversation
    // and can close the DB out from under it. The front-end asks first (it has the
    // sentence to show); this is the backstop for any other caller.
    if (busy_.load()) {
        debugLogWarn("[Runtime] newChat refused: a turn is running");
        return;
    }
    reinitConversation();
}

void SessionRuntime::reinitConversation() {
    if (!agent_) return;
    agent_->cancel();
    // A new conversation always starts a new database file (design 02, 3.4: the
    // lifecycle is defined by what the database does -- New Session is a new file,
    // and /clear no longer exists to mean "same file, empty memory").
    if (storage_.isOpen()) storage_.closeDatabase();
    agent_->setSink(nullptr);
    totalPromptTokens_.store(0, std::memory_order_relaxed);
    totalCompletionTokens_.store(0, std::memory_order_relaxed);
    agent_->clearSession();
    // System prompt first: buildChatRequest() inserts its dynamic system block
    // right after the fixed system messages, so the session must start with one.
    {
        std::string sp = activePromptContent();
        agent_->setSystemPrompt(sp);
        agent_->addPersistedMessage(Message::System(sp));
    }
    injectFixedBlocks();
    // A front-end redraws from the database; F3 starts a
    // new one, and either way the view is rebuilt from scratch.
    // The block the model saw when those skills were injected, rebuilt from the row:
    // a pointer per skill, never the bodies (a body would ride every request again).
    if (!usedSkills_.empty()) {
        std::string block = "[Skills] active:";
        for (const auto& s : usedSkills_)
            block += "\n- " + s;
        block += "\nRe-read that file before relying on its details.";
        agent_->setTurnSkillBlock(block);
    }
    if (onSessionReset) onSessionReset();
}

bool SessionRuntime::useSessionFile(const std::string& dbPath) {
    if (!agent_ || dbPath.empty()) return false;

    // Taken before either branch touches the session: switching the database file
    // must not cost the session its role prompt and its two fixed context blocks.
    const std::vector<Message> prefix = takeFixedPrefix();

    std::error_code ec;
    if (fs::is_regular_file(dbPath, ec)) {
        switchToDialog(dbPath); // existing session: open it and load its history
        restoreFixedPrefix(prefix);
        return true;
    }
    // A file that is only here because somebody typed the flag wrong would send
    // every turn into a session nobody can find again.
    fs::path parent = fs::path(dbPath).parent_path();
    if (!parent.empty()) fs::create_directories(parent, ec);

    const std::string oldPath = storage_.currentPath();
    agent_->cancel();
    agent_->clearSession();
    storage_.closeDatabase();
    if (!storage_.createDatabase(dbPath)) {
        debugLogWarnf("[Runtime] cannot create the session database '%s'", dbPath.c_str());
        if (!oldPath.empty()) storage_.openDatabase(oldPath);
        agent_->setSink(&sink_);
        return false;
    }
    agent_->setSink(&sink_);
    debugLogInfof("[Runtime] session database: %s", dbPath.c_str());
    restoreFixedPrefix(prefix);
    if (onSessionReset) onSessionReset();
    return true;
}

std::vector<Message> SessionRuntime::takeFixedPrefix() const {
    std::vector<Message> prefix;
    if (!agent_) return prefix;
    for (const auto& msg : agent_->getSession().getContextMessages()) {
        if (msg.role != "system") break; // a prefix, not every system message ever
        prefix.push_back(msg);
    }
    return prefix;
}

void SessionRuntime::restoreFixedPrefix(const std::vector<Message>& prefix) {
    if (!agent_ || prefix.empty()) return;
    const std::vector<Message> now = agent_->getSession().getContextMessages();
    if (!now.empty() && now.front().role == "system") return; // it survived the switch
    for (const auto& msg : prefix)
        agent_->addPersistedMessage(msg);
    debugLogf("[Runtime] fixed prefix restored (%zu message(s))", prefix.size());
}

void SessionRuntime::switchToDialog(const std::string& dbPath) {
    if (!agent_) return;
    // Cancels the turn and closes the database: refused while a turn runs. A
    // front-end checks first for the message; this is the backstop.
    if (busy_.load()) {
        debugLogWarn("[Runtime] switchToDialog refused: a turn is running");
        return;
    }
    agent_->cancel();

    const std::string oldPath = storage_.currentPath();
    agent_->clearSession();

    storage_.closeDatabase();
    if (!storage_.openDatabase(dbPath)) {
        debugLogWarn("[Runtime] Failed to open, reverting to previous database");
        if (!storage_.openDatabase(oldPath)) {
            storage_.createDatabase(sessionsDir_ + "/recovery.db");
        }
    }
    agent_->setSink(&sink_);
    try {
        agent_->loadFromStorage();
    } catch (const std::exception& e) {
        debugLogf("[Runtime] loadFromStorage exception: %s", e.what());
    }
    // The skills this session was told about, from the same state row (design 02,
    // 3.2: this column belongs to the runtime). Agent restored the rest.
    usedSkills_.clear();
    try {
        const auto j = nlohmann::json::parse(storage_.state().usedSkills);
        if (j.is_array())
            for (const auto& e : j)
                if (e.is_string()) usedSkills_.push_back(e.get<std::string>());
    } catch (const std::exception&) {
        // No skills recorded, or a row from an older build: an empty list is right.
    }
    if (onSessionReset) onSessionReset();
}

std::vector<SessionInfo> SessionRuntime::listSessions() const {
    std::vector<SessionInfo> out;
    std::error_code ec;
    for (const auto& entry : fs::directory_iterator(sessionsDir_, ec)) {
        if (ec) {
            ec.clear();
            continue;
        }
        if (!entry.is_regular_file(ec)) continue;
        if (entry.path().extension() != ".db") continue;
        SessionInfo info;
        info.path = entry.path().string();
        // Read-only, one row: a picker must never create or migrate a database it
        // is only listing. A file written before titles existed simply has none.
        info.title = readSessionTitle(info.path);
        std::error_code tec;
        const auto written = fs::last_write_time(entry.path(), tec);
        if (!tec) {
            // file_clock -> system_clock without C++20's clock_cast, which older
            // MSVC toolchains do not ship.
            const auto asSystem = std::chrono::time_point_cast<std::chrono::seconds>(
                written - decltype(written)::clock::now() + std::chrono::system_clock::now());
            info.updatedAt = static_cast<long long>(asSystem.time_since_epoch().count());
        }
        out.push_back(std::move(info));
    }
    // Most recently written first: a session continued today belongs at the top,
    // not wherever its creation timestamp puts it.
    std::sort(out.begin(), out.end(), [](const SessionInfo& a, const SessionInfo& b) {
        if (a.updatedAt != b.updatedAt) return a.updatedAt > b.updatedAt;
        return a.path > b.path;
    });
    return out;
}

void SessionRuntime::switchPrompt(int index) {
    if (!agent_ || busy_.load()) return; // only while idle
    if (index < 0 || index >= static_cast<int>(promptFiles_.size())) return;
    if (index == activePromptIndex_) return;
    activePromptIndex_ = index;
    agent_->replaceSystemPrompt(activePromptContent());
}

std::string SessionRuntime::activePromptContent() const {
    // A host that supplied the role as text never wants the filesystem consulted: an
    // SDK session has no prompts directory, and seeding one would be a side effect it
    // did not ask for (design 02, 3.8).
    if (!roleText_.empty()) return roleText_;
    if (activePromptIndex_ < 0 || activePromptIndex_ >= static_cast<int>(promptFiles_.size())) {
        // Nothing to load: every prompt file was deleted and seeding failed. An
        // empty system prompt makes the agent fall back to "all tools allowed",
        // which is loud in the logs but never crashes on an out-of-range index.
        debugLog("[Runtime] No role prompt available -- empty system prompt");
        return {};
    }
    return loadPromptFile(promptFiles_[static_cast<size_t>(activePromptIndex_)], promptsDir());
}

void SessionRuntime::setModel(const std::string& model) {
    // A model swap under a live request changes what the next round is sent to and
    // resets the context window mid-turn; refused while a turn runs.
    if (busy_.load()) {
        debugLogWarn("[Runtime] setModel refused: a turn is running");
        return;
    }
    config_.model = model;
    if (agent_) {
        agent_->setModel(model);
        // config_.contextWindow, not 0: 0 already means "auto-detect", while a
        // literal 0 here threw away an explicit override on every model switch.
        agent_->setContextWindow(config_.contextWindow);
    }
    saveConfig(config_);
}

void SessionRuntime::setMcpEnabled(const std::string& name, bool enabled) {
    if (!mcpManager_) return;
    if (busy_.load()) {
        // Idle-only by design: start/stop touches the process tree and the tool
        // table, and neither may interleave with a running turn.
        debugLogWarnf("[Runtime] setMcpEnabled('%s') refused: a turn is running", name.c_str());
        return;
    }
    mcpManager_->setEnabled(name, enabled);
    // The capability map is rebuilt at the next turn boundary (it names the tools
    // that are actually registered), so nothing to inject here.
}

void SessionRuntime::saveApiKeyAndConnect(const std::string& apiKey) {
    config_.apiKey = apiKey;
    config_.loaded = true;
    config_.loadError.clear();
    if (!saveApiKey(config_.apiKey)) config_.loadError = "Failed to save API key";
    client_.setConfig(config_);
    config_.loadError.clear();
}

void SessionRuntime::saveFullConfig(const AppConfig& next) {
    // One source of truth: the dialog edits a copy of AppConfig and hands it back,
    // so a key that exists in AppConfig cannot be silently dropped by the panel.
    // applyEditableConfig() is the only copy point: it used to be sixteen assignments
    // right here, and the four fields it forgot (readonly_dispatch, desktop_notify,
    // desktop_autostart, model_prices) were saved-to-nothing -- the dialog looked
    // like it worked and config.toml never changed.
    const std::string previousPython = config_.pythonPath;
    const bool previousOsc = config_.oscStatus;
    applyEditableConfig(config_, next);
    config_.loaded = true;
    config_.loadError.clear();

    // configPath travels with the config that was loaded, so a session started on
    // another file (or a test's temp file) writes back to that file.
    if (!saveConfig(config_, config_.configPath)) config_.loadError = "Failed to save config file!";

    client_.setConfig(config_);
    // osc_status is a live switch here: the OSC sender is started once at launch,
    // so a saved "off" that needed a restart is exactly the half-wiring this
    // function exists to remove. terminalStatusEnabled_ is the front-end's veto
    // (headless stream mode turns OSC off on purpose), not the user's choice.
    if (previousOsc != config_.oscStatus && terminalStatusEnabled_)
        terminal_status::init(config_.oscStatus);
    // The auto-detection cache is keyed on nothing; a changed python path must
    // invalidate it, or the new setting is ignored for the rest of the process.
    if (previousPython != config_.pythonPath) resetPytoolCache();
    // Tool-table writes must not race the agent thread: ToolRegistry's maps are a
    // bare unordered_map and the Agent iterates them in buildChatRequest() ->
    // getFilteredToolDefinitions(). While a turn (or a squad -- it sets the same
    // busy flag) is running, both the rebuild and the Agent setters are deferred
    // to the next turn boundary (runTurnLoop). This is the pre-existing F2 race
    // the MCP design surfaced; it is fixed here rather than worked around.
    if (busy_.load()) {
        toolsReloadRequested_.store(true);
        debugLogf("[Runtime] config saved during a running turn: tool reload deferred");
    } else {
        setupTools(); // re-register tools with new workspace path
        applyConfigToAgent();
    }
    config_.loadError.clear();
}

void SessionRuntime::refreshModels() {
    if (modelsLoading_.exchange(true)) return; // already loading
    joinModelsThread();
    modelsThread_ = std::thread([this] {
        std::string err;
        auto models = client_.fetchModels(&err);
        if (!models.empty()) {
            std::lock_guard<std::mutex> lk(modelsMutex_);
            availableModels_ = std::move(models);
        }
        modelsLoading_.store(false);
        if (onModelsUpdated) onModelsUpdated();
    });
}

std::vector<ModelInfo> SessionRuntime::getAvailableModels() const {
    std::lock_guard<std::mutex> lk(modelsMutex_);
    return availableModels_;
}
