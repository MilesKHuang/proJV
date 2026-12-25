// goal: the tool table -- builtin dial, host tools, and squad worker source A/B
// (design 02, 3.4).
//
// Three questions, all answerable without a model that "knows" anything:
//   * BuiltinTools::None leaves no built-in tool: a call to read_file fails;
//   * BuiltinTools::All offers it, and a host tool registered with use() is callable;
//   * a squad worker does NOT inherit the host's tools by default (path A) and DOES when
//     the host asks for the shared table (path B).
//
// The A/B half already lives in tests/unit/test_sdk_tool_paths.cpp (it needs the engine's
// own fixtures); this file covers the dial and the host tool, which are SDK-level.
#include "support.h"

#include <fstream>

int main(int argc, char** argv) {
    ex::Checks c;
    const std::filesystem::path ws = ex::tmpDir("projv_tools_goal");
    const std::filesystem::path file = ws / "present.txt";
    {
        std::ofstream f(file);
        f << "hello\n";
    }

    // --- the dial -------------------------------------------------------------
    auto callReadFile = [&](projv::BuiltinTools dial, ex::Checks& checks) {
        bool sawResult = false;
        bool ok = false;
        projv::HarnessConfig cfg = ex::config(ws, argc, argv, [&](const auto& msgs) {
            projv::TestReply r;
            if (ex::rounds(msgs) == 0) {
                r.text = "reading";
                r.calls.push_back(
                    {"read_file", std::string("{\"path\":") + ex::json(file.string()) + "}"});
            } else {
                r.text = "done";
            }
            return r;
        });
        cfg.builtin = dial;
        projv::Harness h(cfg);
        h.onEvent = [&](const projv::Event& e) {
            if (e.kind != projv::EventKind::ToolResult) return;
            sawResult = true;
            ok = e.ok;
        };
        h.ask("read it");
        checks.check(sawResult, "the call reached the table");
        return ok;
    };
    c.check(callReadFile(projv::BuiltinTools::All, c), "All: read_file works");
    c.check(!callReadFile(projv::BuiltinTools::None, c), "None: read_file is not there");

    // --- a host tool ----------------------------------------------------------
    {
        int called = 0;
        bool toolOk = false;
        projv::HarnessConfig cfg = ex::config(ws, argc, argv, [&](const auto& msgs) {
            projv::TestReply r;
            if (ex::rounds(msgs) == 0) {
                r.text = "calling the host";
                r.calls.push_back({"local_time", "{}"});
            } else {
                r.text = "thanks";
            }
            return r;
        });
        projv::Harness h(cfg);
        c.check(h.use({"local_time",
                       "returns the local time",
                       {},
                       [&called](const std::string&) {
                           ++called;
                           return std::string("12:00");
                       }}),
                "use() accepted the host tool");
        h.onEvent = [&](const projv::Event& e) {
            if (e.kind == projv::EventKind::ToolResult) toolOk = e.ok;
        };
        h.ask("what time is it?");
        c.check(called == 1, "the model reached the host function");
        c.check(toolOk, "and the call succeeded");
    }
    return c.exitCode("tools_goal");
}
