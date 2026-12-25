// proJV TUI -- F5 MCP server panel.
//
// Reads the shell's snapshot (name / description / protocol / connection state / last
// error / tool count) and calls two verbs (toggle, restart). It does not hold a
// mcp::Manager*: the panel paints values, the shell owns the process table.
#include "tui/mcp_view.h"

#include "view/view_model.h"

#include <ftxui/component/component.hpp>
#include <ftxui/component/event.hpp>
#include <ftxui/dom/elements.hpp>

#include <functional>
#include <memory>
#include <string>
#include <vector>

using namespace ftxui;

namespace mcp_view {
namespace {

std::vector<McpServerState> rows(TuiApp& app) {
    return app.mcpServers();
}

std::string selectedName(const std::vector<McpServerState>& list, int index) {
    if (index < 0 || index >= static_cast<int>(list.size())) return std::string();
    return list[static_cast<size_t>(index)].name;
}

const McpServerState* selectedRow(const std::vector<McpServerState>& list, int index) {
    if (index < 0 || index >= static_cast<int>(list.size())) return nullptr;
    return &list[static_cast<size_t>(index)];
}

} // namespace

Component makeMcpDialog(TuiApp& app, std::function<void()> onClose) {
    auto entries = std::make_shared<std::vector<std::string>>();
    auto selected = std::make_shared<int>(0);

    MenuOption opt;
    opt.on_enter = [&app, selected] {
        if (app.isBusy()) return;
        const std::vector<McpServerState> list = rows(app);
        const McpServerState* row = selectedRow(list, *selected);
        if (!row) return;
        app.setMcpEnabled(row->name, !row->enabled);
    };

    Component menu = Menu(entries.get(), selected.get(), opt);

    Component restartBtn = Button("Restart", [&app, selected] {
        if (app.isBusy()) return;
        const std::string name = selectedName(rows(app), *selected);
        if (!name.empty()) app.restartMcp(name);
    });
    Component closeBtn = Button("Done", onClose);
    Component buttons = Container::Horizontal({restartBtn, closeBtn});
    Component container = Container::Vertical({menu, buttons});

    auto root = container | CatchEvent([&app, selected, onClose](Event e) {
                    if (e == Event::Escape) {
                        onClose();
                        return true;
                    }
                    if (e.is_character() && (e.character() == "r" || e.character() == "R")) {
                        if (!app.isBusy()) {
                            const std::string name = selectedName(rows(app), *selected);
                            if (!name.empty()) app.restartMcp(name);
                        }
                        return true;
                    }
                    return false;
                });

    return Renderer(root, [&app, entries, selected, menu, restartBtn, closeBtn] {
        // Rebuild the rows every frame: the connection state and the tool count change
        // behind the panel's back, as workers finish their handshake.
        const std::vector<McpServerState> list = rows(app);
        entries->clear();
        for (const McpServerState& s : list) {
            std::string line = s.enabled ? "[x] " : "[ ] ";
            line += s.name;
            if (!s.protocol.empty()) line += "  " + s.protocol;
            if (!s.connState.empty()) line += "  " + s.connState;
            if (!s.tools.empty()) line += "  " + std::to_string(s.tools.size()) + " tools";
            if (!s.trusted) line += "  (needs \"trusted\": true)";
            entries->push_back(line);
        }
        if (entries->empty()) entries->push_back("(no servers in projv_files/mcp.json)");
        if (*selected >= static_cast<int>(entries->size()))
            *selected = static_cast<int>(entries->size()) - 1;
        if (*selected < 0) *selected = 0;

        Elements els;
        els.push_back(text("MCP Servers") | bold);
        els.push_back(separator());
        els.push_back(menu->Render() | frame | size(HEIGHT, LESS_THAN, 14));
        // Purpose and error of the selected server: the same line P3 gives the model, so
        // what F5 shows and what the model is told cannot diverge.
        if (const McpServerState* row = selectedRow(list, *selected)) {
            if (!row->description.empty()) els.push_back(text(row->description) | dim);
            if (!row->lastError.empty()) els.push_back(text(row->lastError));
        }
        els.push_back(separator());
        if (app.isBusy())
            els.push_back(text(view_model::busyRefusal()) | dim);
        else
            els.push_back(text("Enter toggle \xc2\xb7 R restart \xc2\xb7 Esc close") | dim);
        els.push_back(hbox({restartBtn->Render(), text("  "), closeBtn->Render()}));
        return vbox(std::move(els)) | border;
    });
}

} // namespace mcp_view
