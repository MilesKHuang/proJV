// view_model_json.cpp -- the serialization half of the view model
#include "view/view_model.h"
#include "json.hpp"
#include "view/speaker_slots.h"
#include "core/context/session.h"
#include "view/status.h"
#include <algorithm>
#include <cstdio>

namespace view_model {

namespace {

nlohmann::json chatRowJson(const ChatRow& r) {
    nlohmann::json j;
    j["kind"] = r.kind;
    j["label"] = r.label;
    j["label_color"] = r.labelColor;
    j["border_color"] = r.borderColor;
    j["speaker"] = r.speaker;
    j["text"] = r.text;
    j["text_color"] = r.textColor;
    j["markdown"] = r.markdown;
    j["bold"] = r.bold;
    j["extra"] = r.extra;
    j["extra_color"] = r.extraColor;
    j["reasoning_head"] = r.reasoningHead;
    j["reasoning_body"] = r.reasoningBody;
    j["reasoning_summary"] = r.reasoningSummary;
    j["reasoning_expanded"] = r.reasoningExpanded;
    j["earlier_omitted"] = r.earlierOmitted;
    j["vote"] = r.vote;
    j["dissent"] = r.dissent;
    j["synthetic"] = r.synthetic;
    j["key"] = r.key;
    j["collapsible"] = r.collapsible;
    j["collapsed"] = r.collapsed;
    j["summary"] = r.summary;
    j["status"] = r.status;
    j["diff_summary"] = r.diffSummary;
    j["diff_text"] = r.diffText;
    j["extra_full"] = r.extraFull;
    j["lines"] = r.lines;
    j["duration_text"] = r.durationText;
    if (!r.children.empty()) {
        nlohmann::json kids = nlohmann::json::array();
        for (const auto& c : r.children)
            kids.push_back(chatRowJson(c));
        j["children"] = kids;
    }
    return j;
}

nlohmann::json segmentsJson(const std::vector<Segment>& segs) {
    nlohmann::json out = nlohmann::json::array();
    for (const auto& s : segs)
        out.push_back({{"text", s.text}, {"color", s.color}});
    return out;
}

nlohmann::json rowsJson(const std::vector<std::string>& rows) {
    nlohmann::json out = nlohmann::json::array();
    for (const auto& r : rows)
        out.push_back(r);
    return out;
}

nlohmann::json approvalJson(const ApprovalPanel& p) {
    return {{"visible", p.visible},
            {"title", p.title},
            {"intro", p.intro},
            {"command", p.command},
            {"targets", rowsJson(p.targets)},
            {"more_targets", p.moreTargets},
            {"explain", p.explain},
            {"undo", p.undo},
            {"show_always", p.showAlways},
            {"buttons", rowsJson(p.buttons)}};
}

nlohmann::json configJson(const ConfigPanel& p) {
    nlohmann::json fields = nlohmann::json::array();
    for (const auto& f : p.fields) {
        fields.push_back({{"label", f.label},
                          {"value", f.value},
                          {"kind", f.kind},
                          {"options", rowsJson(f.options)},
                          {"index", f.index},
                          {"checked", f.checked}});
    }
    return {{"visible", p.visible},
            {"title", p.title},
            {"hint", p.hint},
            {"fields", fields},
            {"buttons", rowsJson(p.buttons)}};
}

nlohmann::json mcpJson(const McpPanel& p) {
    nlohmann::json rows = nlohmann::json::array();
    for (const auto& r : p.rows) {
        rows.push_back({{"enabled", r.enabled},
                        {"trusted", r.trusted},
                        {"name", r.name},
                        {"protocol", r.protocol},
                        {"state", r.state},
                        {"tools", r.tools}});
    }
    return {{"visible", p.visible},          {"rows", rows},     {"selected", p.selected},
            {"purpose", p.purpose},          {"error", p.error}, {"hint", p.hint},
            {"buttons", rowsJson(p.buttons)}};
}

nlohmann::json listJson(const ListPanel& p) {
    return {{"visible", p.visible},
            {"title", p.title},
            {"hint", p.hint},
            {"rows", rowsJson(p.rows)},
            {"selected", p.selected}};
}

} // namespace

std::string toJson(const Screen& s) {
    nlohmann::json chat = nlohmann::json::array();
    for (const auto& r : s.chat)
        chat.push_back(chatRowJson(r));

    nlohmann::json agents = nlohmann::json::array();
    for (const auto& a : s.agents) {
        agents.push_back({{"tag", a.tag},
                          {"name", a.name},
                          {"activity", a.activity},
                          {"detail", a.detail},
                          {"slot", a.slot},
                          {"idle", a.idle},
                          {"is_supervisor", a.isSupervisor},
                          {"unit_cols", a.unitCols}});
    }
    nlohmann::json tasks = nlohmann::json::array();
    for (const auto& t : s.tasks) {
        tasks.push_back({{"tag", t.tag},
                         {"activity", t.activity},
                         {"detail", t.detail},
                         {"unit_cols", t.unitCols}});
    }
    nlohmann::json todo = nlohmann::json::array();
    for (const auto& r : s.todo)
        todo.push_back({{"text", r.text}, {"label", r.label}, {"kind", r.kind}});

    nlohmann::json slash = nlohmann::json::array();
    for (const auto& r : s.slashRows) {
        slash.push_back({{"name", r.name}, {"args", r.args}, {"desc", r.desc}});
    }

    nlohmann::json themeFields = nlohmann::json::array();
    for (const auto& f : s.themeEditor.fields)
        themeFields.push_back(f);

    nlohmann::json helpRows = nlohmann::json::array();
    for (const auto& h : s.help.rows)
        helpRows.push_back({{"key", h.key}, {"desc", h.desc}});

    nlohmann::json j;
    j["version"] = s.version;
    j["modal"] = s.modal;
    j["dock"] = s.dock;

    j["engine"] = {{"phase", s.phaseName},
                   {"phase_color", s.phaseColor},
                   {"busy", s.busy},
                   {"spinner", s.spinnerFrame},
                   {"model", s.model},
                   {"workspace", s.workspace},
                   {"role", s.roleName},
                   {"role_index", s.roleIndex},
                   {"prompt_files", s.promptFiles},
                   {"queued", s.queued}};

    j["chat"] = {{"rows", chat},
                 {"streaming",
                  {{"visible", s.streaming.visible},
                   {"has_reasoning", s.streaming.hasReasoning},
                   {"reasoning_head", s.streaming.reasoningHead},
                   {"reasoning_body", s.streaming.reasoningBody},
                   {"earlier_omitted", s.streaming.earlierOmitted},
                   {"has_content", s.streaming.hasContent},
                   {"content_head", s.streaming.contentHead},
                   {"content", s.streaming.content}}}};

    nlohmann::json pills = nlohmann::json::array();
    for (const auto& p : s.input.pills)
        pills.push_back({{"kind", p.kind}, {"target", p.target}, {"label", p.label}});
    j["input"] = {{"text", s.input.text},
                  {"cursor", s.input.cursor},
                  {"placeholder", s.input.placeholder},
                  // The composed line is in the snapshot too: the chip row and the
                  // string a click would send cannot disagree.
                  {"pills", pills},
                  {"composed", view_model::composeInput(s.input)}};
    j["slash"] = {{"open", s.slashOpen},   {"selected", s.slashSelected}, {"first", s.slashFirst},
                  {"above", s.slashAbove}, {"below", s.slashBelow},       {"rows", slash}};

    j["agents"] = {{"empty", s.agentsEmpty}, {"rows", agents}};
    j["tasks"] = {{"empty", s.tasksEmpty}, {"rows", tasks}};
    j["todo"] = {{"title", s.todoTitle}, {"empty", s.todoEmpty}, {"rows", todo}};

    j["status_line"] = {{"text", s.statusText},
                        {"color", s.statusColor},
                        {"spinner", s.statusSpinner},
                        {"squad", s.squadStatus}};
    j["status_bar"] = segmentsJson(s.statusBar);
    j["keycaps"] = segmentsJson(s.keycaps);

    j["approval"] = approvalJson(s.approval);
    j["config"] = configJson(s.config);
    j["mcp"] = mcpJson(s.mcp);
    j["open"] = listJson(s.open);
    j["model"] = listJson(s.modelList);
    j["theme"] = listJson(s.themeList);
    j["theme_editor"] = {{"visible", s.themeEditor.visible},
                         {"title", s.themeEditor.title},
                         {"fields", themeFields},
                         {"selected", s.themeEditor.selected},
                         {"field", s.themeEditor.field},
                         {"hex", s.themeEditor.hex},
                         {"hint", s.themeEditor.hint},
                         {"buttons", rowsJson(s.themeEditor.buttons)}};
    j["help"] = {{"visible", s.help.visible},
                 {"title", s.help.title},
                 {"rows", helpRows},
                 {"hint", s.help.hint},
                 {"buttons", rowsJson(s.help.buttons)}};
    j["quit"] = {{"visible", s.quit.visible},
                 {"title", s.quit.title},
                 {"body", s.quit.body},
                 {"buttons", rowsJson(s.quit.buttons)}};
    j["welcome"] = {{"visible", s.welcome.visible}, {"title", s.welcome.title},
                    {"body", s.welcome.body},       {"key_label", s.welcome.keyLabel},
                    {"button", s.welcome.button},   {"hint", s.welcome.hint}};

    // 2-space indent, keys sorted, UTF-8 not escaped: a human reads a diff of
    // two snapshots and sees Chinese text as Chinese text.
    return j.dump(2, ' ', false, nlohmann::json::error_handler_t::replace) + "\n";
}

} // namespace view_model
