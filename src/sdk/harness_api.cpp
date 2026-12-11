// The harness's public methods: the three ways in (ask / submitAsync / appendImage),
// the structured command assembly (activate), the inventories, and the session state.
//
// Nothing in this file parses a command. ask() goes straight into a turn (W1), and
// activate() builds one canonical line out of values the engine listed and hands it
// to submit() -- the only parser, so "/<squad>" and "/skill" keep exactly one
// implementation each (design 3.5).
#include "sdk/harness_impl.h"

#include "core/agent/squad_config.h"
#include "core/agent/squad_runner.h"
#include "core/context/image_input.h"
#include "core/context/skill_index.h"

#include <filesystem>
#include <future>

namespace fs = std::filesystem;

namespace projv {

namespace {

// A payload must never be able to become a command of its own. submit() dispatches on
// the whole trimmed line, so there are exactly two things to neutralise: a leading
// '/' (which would read as the next command token) and a newline (which would break
// the one-line contract every notice and transcript row relies on).
std::string escapePayload(const std::string& raw) {
    std::string s;
    s.reserve(raw.size());
    for (char c : raw)
        s += (c == '\r' || c == '\n') ? ' ' : c;
    const size_t b = s.find_first_not_of(" \t");
    if (b == std::string::npos) return std::string();
    s = s.substr(b);
    if (!s.empty() && s[0] == '/') s.insert(s.begin(), ' ');
    return s;
}

// config.json's description, for listSquads(): the folder name alone does not tell a
// caller whether the workflow is worth minutes of model time.
std::string squadDescription(const std::string& dir) {
    SquadConfig c;
    std::string err;
    if (!SquadConfig::loadFromJson((fs::path(dir) / "config.json").string(), c, err))
        return std::string();
    return c.description;
}

} // namespace

const std::string& Harness::error() const {
    static const std::string kEmpty;
    return impl_ ? impl_->error : kEmpty;
}

bool Harness::ok() const {
    return impl_ && impl_->ok;
}
const std::string& Harness::workspace() const {
    return impl_->rt.workspace();
}
const std::string& Harness::askError() const {
    return impl_->askError;
}

std::string Harness::ask(const std::string& text) {
    if (!impl_->ok) {
        impl_->askError = "harness not initialized: " + impl_->error;
        return {};
    }
    auto promise = std::make_shared<std::promise<Impl::AskResult>>();
    auto future = promise->get_future();
    Impl::Item item;
    item.text = text;
    item.answer = true;
    item.done = promise;
    impl_->enqueue(std::move(item));
    Impl::AskResult result = future.get();
    impl_->askError = result.error;
    return result.text;
}

void Harness::submitAsync(const std::string& text) {
    if (!impl_->ok || text.empty()) return;
    Impl::Item item;
    item.text = text;
    impl_->enqueue(std::move(item));
}

bool Harness::appendImage(const std::string& path, const std::string& prompt) {
    if (!impl_->ok) return false;
    std::vector<ImageAttachment> images;
    std::string err;
    if (!image_input::loadAttachments({path}, impl_->rt.workspace(), images, err)) {
        impl_->askError = err;
        return false;
    }
    Impl::Item item;
    item.text = prompt.empty() ? std::string("Describe the attached image(s).") : prompt;
    item.images = std::move(images);
    item.answer = true;
    auto promise = std::make_shared<std::promise<Impl::AskResult>>();
    auto future = promise->get_future();
    item.done = promise;
    impl_->enqueue(std::move(item));
    Impl::AskResult result = future.get();
    impl_->askError = result.error;
    return result.error.empty();
}

// activate(): structured values in, ONE canonical command line out, submit() parses
// it. The name comes from the object the engine listed, so a typo is impossible; the
// payload is escaped so it can never become a command of its own.
bool Harness::activate(Func f, const std::string& payload) {
    if (!impl_->ok) return false;
    std::string line;
    switch (f) {
    case Func::Wish:
        if (escapePayload(payload).empty()) return false;
        line = "/wish " + escapePayload(payload);
        break;
    case Func::Compress:
        line = "/compress";
        break;
    case Func::EndTask:
        line = payload.empty() ? std::string("/end_task") : "/end_task " + escapePayload(payload);
        break;
    case Func::Approval:
        line = payload.empty() ? std::string("/approval") : "/approval " + escapePayload(payload);
        break;
    case Func::Squad:
    case Func::Skill:
    default:
        return false; // these need the object overload: an identity, not a string
    }
    Impl::Item item;
    item.text = std::move(line);
    impl_->enqueue(std::move(item));
    return true;
}

bool Harness::activate(Func f, const SquadInfo& squad, const std::string& demand) {
    if (!impl_->ok || f != Func::Squad || squad.name.empty()) return false;
    Impl::Item item;
    item.text = "/" + squad.name + " " + escapePayload(demand);
    impl_->enqueue(std::move(item));
    return true;
}

bool Harness::activate(Func f, const SkillInfo& skill, const std::string& text) {
    if (!impl_->ok || f != Func::Skill || skill.name.empty()) return false;
    Impl::Item item;
    item.text = "/skill " + skill.name + (text.empty() ? std::string() : " " + escapePayload(text));
    impl_->enqueue(std::move(item));
    return true;
}

bool Harness::use(const CustomTool& tool) {
    if (!impl_->ok || tool.name.empty() || !tool.run) return false;
    // Between turns only: the registry's maps are read by the turn thread unlocked.
    if (isBusy()) {
        impl_->askError = "use() refused: a turn is running";
        return false;
    }
    SessionRuntime::CustomTool c;
    c.def.name = tool.name;
    c.def.description = tool.description;
    for (const ToolParam& p : tool.parameters) c.def.parameters.push_back(toEngine(p));
    c.run = tool.run;
    impl_->rt.addCustomTool(c);
    return true;
}

std::vector<SquadInfo> Harness::listSquads() const {    std::vector<SquadInfo> out;
    if (!impl_->ok) return out;
    const std::string dir = impl_->rt.squadsDir();
    if (dir.empty()) return out;
    for (const std::string& name : ::SquadRunner::listSquads(dir)) {
        SquadInfo info;
        info.name = name;
        info.path = (fs::path(dir) / name).string();
        info.description = squadDescription(info.path);
        out.push_back(std::move(info));
    }
    return out;
}

std::vector<SkillInfo> Harness::listSkills() const {
    std::vector<SkillInfo> out;
    if (!impl_->ok) return out;
    for (const skill_index::Doc& d : impl_->rt.skillDocs())
        out.push_back(SkillInfo{d.name, d.description, d.path});
    return out;
}

bool Harness::loadSession(const std::string& dbPath) {
    if (!impl_->ok || !impl_->cfg.persistToDisk) {
        impl_->askError = "loadSession needs persistToDisk = true";
        return false;
    }
    return impl_->rt.useSessionFile(dbPath);
}

void Harness::newChat() {
    impl_->rt.newChat();
}

bool Harness::persistsToDisk() const {
    return impl_->cfg.persistToDisk;
}

size_t Harness::pendingCount() const {
    std::lock_guard<std::mutex> lk(impl_->mutex);
    return impl_->queue.size();
}

bool Harness::isBusy() const {
    {
        std::lock_guard<std::mutex> lk(impl_->mutex);
        if (impl_->working || !impl_->queue.empty()) return true;
    }
    return impl_->rt.isBusy();
}

void Harness::waitIdle() {
    std::unique_lock<std::mutex> lk(impl_->mutex);
    impl_->idle.wait(lk, [this] { return !impl_->working && impl_->queue.empty(); });
}

void Harness::cancel() {
    impl_->rt.cancel();
}

bool Harness::turnFailed() const {
    return impl_->rt.agent() && impl_->rt.agent()->turnFailed();
}

const std::string& Harness::turnError() const {
    static const std::string kEmpty;
    return impl_->rt.agent() ? impl_->rt.agent()->turnError() : kEmpty;
}

} // namespace projv
