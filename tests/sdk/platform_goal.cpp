// goal: the platform surface -- BuiltinTools::NoShell, PlatformHooks (canWrite,
// readAsset) and memoryPrompt (design 07 sections 3.2-3.4, design 08 M0).
//
// Five questions, every one answerable without a model or a key:
//   * NoShell leaves the file tools in the table and drops everything that needs a
//     child process -- and the model cannot see the dropped ones either (they are
//     absent from the capability map in the request, not just refused);
//   * a call to exec_shell comes back as an error while read_file works;
//   * canWrite: a write the host vetoes is refused, the file is not created, the
//     same write to an allowed path succeeds, and a read of the vetoed path is
//     still fine (reads are never restricted);
//   * readAsset: the role prompt comes from the host's package although no prompt
//     file exists on disk, and the same reader lists the prompt names;
//   * memoryPrompt: the [MEMORY] block carries the host's text instead of the
//     built-in one, and leaves the sections alone.
#include "support.h"

#include <fstream>
#include <iterator>
#include <string>
#include <utility>
#include <vector>

namespace {

std::string readAll(const std::filesystem::path& p) {
    std::ifstream in(p, std::ios::binary);
    return std::string((std::istreambuf_iterator<char>(in)), std::istreambuf_iterator<char>());
}

} // namespace

int main(int argc, char** argv) {
    ex::Checks c;
    const std::filesystem::path ws = ex::tmpDir("projv_platform_goal");
    {
        std::ofstream f(ws / "present.txt");
        f << "hello\n";
    }
    const std::string present = (ws / "present.txt").string();

    // --- NoShell: the table ------------------------------------------------
    {
        std::string body; // the first request body this harness sends
        std::vector<std::pair<std::string, bool>> results;
        projv::HarnessConfig cfg = ex::config(ws, argc, argv, [&](const auto& msgs) {
            projv::TestReply r;
            if (ex::rounds(msgs) == 0) {
                r.text = "trying";
                r.calls.push_back({"exec_shell", "{\"command\":\"echo hi\"}"});
                r.calls.push_back({"read_file", "{\"path\":" + ex::json(present) + "}"});
            } else {
                r.text = "done";
            }
            return r;
        });
        cfg.builtin = projv::BuiltinTools::NoShell;
        cfg.dirs.memory_file = (ws / "memory.md").string();
        projv::Harness h(cfg);
        h.onRequestBody = [&](const std::string& b) {
            if (body.empty()) body = b;
        };
        h.onEvent = [&](const projv::Event& e) {
            if (e.kind == projv::EventKind::ToolResult)
                results.emplace_back(e.name, e.ok);
        };
        h.ask("try the shell and read a file");
        c.check(!body.empty(), "the request body seam fired");
        c.check(body.find("exec_shell") == std::string::npos,
                "NoShell: exec_shell is not in the request the model sees");
        c.check(body.find("task_output") == std::string::npos,
                "NoShell: task_output is not in the request");
        c.check(body.find("format_file") == std::string::npos,
                "NoShell: format_file is not in the request");
        c.check(body.find("read_file") != std::string::npos,
                "NoShell: read_file IS in the request");
        c.check(body.find("write_file") != std::string::npos,
                "NoShell: write_file IS in the request");
        c.check(body.find("update_memory") != std::string::npos,
                "NoShell: memory tool IS in the request");
        c.check(results.size() == 2 && results[0].first == "exec_shell" && !results[0].second,
                "NoShell: exec_shell fails when called anyway");
        c.check(results.size() == 2 && results[1].first == "read_file" && results[1].second,
                "NoShell: read_file works");
    }

    // --- canWrite ---------------------------------------------------------
    {
        const std::filesystem::path allowed = ws / "allowed.txt";
        const std::filesystem::path denied = ws / "denied.txt";
        {
            std::ofstream f(denied, std::ios::binary);
            f << "hand-written\n";
        }
        std::vector<std::pair<std::string, bool>> results;
        std::string refusalText; // what the model was told after the vetoed write
        int asked = 0;
        projv::HarnessConfig cfg = ex::config(ws, argc, argv, [&](const auto& msgs) {
            projv::TestReply r;
            const size_t round = ex::rounds(msgs);
            if (round == 1) {
                for (const auto& m : msgs)
                    if (m.role == "tool") refusalText += m.content;
            }
            if (round == 0) {
                r.calls.push_back({"write_file", "{\"path\":" + ex::json(denied.string()) +
                                                     ",\"content\":\"nope\"}"});
            } else if (round == 1) {
                r.calls.push_back({"write_file", "{\"path\":" + ex::json(allowed.string()) +
                                                     ",\"content\":\"yes\"}"});
            } else if (round == 2) {
                r.calls.push_back({"read_file", "{\"path\":" + ex::json(denied.string()) + "}"});
            } else {
                r.text = "done";
                return r;
            }
            r.text = "working";
            return r;
        });
        cfg.builtin = projv::BuiltinTools::NoShell;
        cfg.platform.canWrite = [&asked](const std::string& path) {
            ++asked;
            return path.find("allowed") != std::string::npos;
        };
        projv::Harness h(cfg);
        h.onEvent = [&](const projv::Event& e) {
            if (e.kind == projv::EventKind::ToolResult)
                results.emplace_back(e.name, e.ok);
        };
        h.ask("write twice and read once");
        c.check(results.size() == 3, "canWrite: three tool results came back");
        if (results.size() == 3) {
            c.check(results[0].first == "write_file", "canWrite: first call was write_file");
            c.check(results[1].first == "write_file" && results[1].second,
                    "canWrite: the allowed write succeeds");
            c.check(results[2].first == "read_file" && results[2].second,
                    "canWrite: reading the vetoed path is still allowed");
        }
        c.check(refusalText.find("refused by the host") != std::string::npos,
                "canWrite: the refusal text reached the model");
        c.check(asked >= 2, "canWrite: the hook was actually asked");
        c.check(readAll(denied) == "hand-written\n",
                "canWrite: the refused write left the file untouched");
        c.check(readAll(allowed) == "yes", "canWrite: the allowed write landed");
    }

    // --- readAsset: the role prompt from the host's package ----------------
    {
        std::string body;
        projv::HarnessConfig cfg = ex::config(ws, argc, argv, [&](const auto&) {
            projv::TestReply r;
            r.text = "ok";
            return r;
        });
        cfg.dirs.prompts_dir = (ws / "no-such-prompts").string();
        cfg.platform.readAsset = [](const std::string& path) -> std::string {
            if (path == "prompts/") return "assistant.md\ncompactor.md\n";
            if (path == "prompts/assistant.md") return "ROLE-FROM-HOST-PACKAGE";
            if (path == "prompts/compactor.md") return "COMPACTOR-FROM-HOST-PACKAGE";
            return "";
        };
        projv::Harness h(cfg);
        h.onRequestBody = [&](const std::string& b) {
            if (body.empty()) body = b;
        };
        h.ask("hi");
        c.check(body.find("ROLE-FROM-HOST-PACKAGE") != std::string::npos,
                "readAsset: the role prompt was read from the host package");
        c.check(body.find("You are proJV") == std::string::npos,
                "readAsset: the built-in seed did not win over the host prompt");
    }

    // --- memoryPrompt ------------------------------------------------------
    {
        const std::filesystem::path mem = ws / "memory.md";
        {
            std::ofstream f(mem);
            f << "# Memory\n\n## Profile\n- likes tea\n\n## Doing\n\n## Achievement\n";
        }
        std::string withPrompt, without;
        auto make = [&](const std::string& prompt, std::string& captured) {
            projv::HarnessConfig cfg = ex::config(ws, argc, argv, [&](const auto&) {
                projv::TestReply r;
                r.text = "ok";
                return r;
            });
            cfg.dirs.memory_file = mem.string();
            cfg.memoryPrompt = prompt;
            projv::Harness h(cfg);
            h.onRequestBody = [&](const std::string& b) {
                if (captured.empty()) captured = b;
            };
            h.ask("hi");
        };
        make("[MEMORY] HOST BLOCK PROMPT: three sections follow.\n", withPrompt);
        make("", without);
        c.check(withPrompt.find("HOST BLOCK PROMPT") != std::string::npos,
                "memoryPrompt: the host's block prompt is in the request");
        c.check(withPrompt.find("Long-term memory of this user") == std::string::npos,
                "memoryPrompt: the built-in header is gone");
        c.check(withPrompt.find("## Profile") != std::string::npos &&
                    withPrompt.find("- likes tea") != std::string::npos,
                "memoryPrompt: the three sections and their items are unchanged");
        c.check(without.find("Long-term memory of this user") != std::string::npos,
                "memoryPrompt: empty keeps the built-in header");

        // A host prompt is injected even while the memory has no items yet: it is
        // what tells the model what to record, so it cannot wait for the first item.
        // The built-in header keeps its old "empty = no block" behaviour.
        {
            std::ofstream f(mem);
            f << "# Memory\n\n## Profile\n\n## Doing\n\n## Achievement\n";
        }
        std::string emptyWithPrompt, emptyWithout;
        make("[MEMORY] EMPTY-MEM PROMPT\n", emptyWithPrompt);
        make("", emptyWithout);
        c.check(emptyWithPrompt.find("EMPTY-MEM PROMPT") != std::string::npos,
                "memoryPrompt: injected even while the memory has no items");
        c.check(emptyWithPrompt.find("## Profile") == std::string::npos,
                "memoryPrompt: ... and no empty sections follow it");
        c.check(emptyWithout.find("Long-term memory of this user") == std::string::npos,
                "memoryPrompt: built-in header still absent when the memory is empty");
    }

    // --- maxToolIters: the counter line, and tools taken away at zero -------
    {
        std::vector<std::string> bodies;
        projv::HarnessConfig cfg = ex::config(ws, argc, argv, [&](const auto& msgs) {
            projv::TestReply r;
            if (ex::rounds(msgs) < 2) {
                r.text = "working";
                r.calls.push_back({"list_dir", "{\"path\":" + ex::json(ws.string()) + "}"});
            } else {
                r.text = "done";
            }
            return r;
        });
        cfg.builtin = projv::BuiltinTools::NoShell;
        cfg.maxToolIters = 2;
        projv::Harness h(cfg);
        h.onRequestBody = [&](const std::string& b) { bodies.push_back(b); };
        h.ask("keep calling tools");
        c.check(bodies.size() == 3, "maxToolIters: three requests went out");
        auto at = [&](size_t i) { return i < bodies.size() ? bodies[i] : std::string(); };
        c.check(at(0).find("[tools left: 2/2]") != std::string::npos,
                "maxToolIters: first request says [tools left: 2/2]");
        c.check(at(1).find("[tools left: 1/2]") != std::string::npos,
                "maxToolIters: second request says [tools left: 1/2]");
        c.check(at(2).find("[tools left: 0/2]") != std::string::npos,
                "maxToolIters: the spent request says [tools left: 0/2]");
        c.check(at(0).find("\"tools\": [") != std::string::npos &&
                    at(1).find("\"tools\": [") != std::string::npos,
                "maxToolIters: tools are offered while the budget lasts");
        c.check(at(2).find("\"tools\": [") == std::string::npos,
                "maxToolIters: the request sent with 0 left carries no tools");
        bool persistedCounter = false;
        for (const projv::ChatItem& row : h.transcriptSince(0))
            if (row.text.find("[tools left") != std::string::npos) persistedCounter = true;
        c.check(!persistedCounter, "maxToolIters: the counter line is request-only, never stored");
    }
    {
        std::vector<std::string> bodies;
        projv::HarnessConfig cfg = ex::config(ws, argc, argv, [&](const auto& msgs) {
            projv::TestReply r;
            if (ex::rounds(msgs) == 0) {
                r.text = "one";
                r.calls.push_back({"list_dir", "{\"path\":" + ex::json(ws.string()) + "}"});
            } else {
                r.text = "done";
            }
            return r;
        });
        cfg.builtin = projv::BuiltinTools::NoShell; // maxToolIters stays at its default 0
        projv::Harness h(cfg);
        h.onRequestBody = [&](const std::string& b) { bodies.push_back(b); };
        h.ask("normal turn");
        bool anyCounter = false;
        for (const auto& b : bodies)
            if (b.find("[tools left") != std::string::npos) anyCounter = true;
        c.check(!anyCounter, "maxToolIters default 0: no counter line anywhere");
    }

    // --- a host tool with an array parameter reaches the request ------------
    {
        std::vector<std::string> bodies;
        projv::HarnessConfig cfg = ex::config(ws, argc, argv, [](const auto&) {
            projv::TestReply r;
            r.text = "ok";
            return r;
        });
        cfg.builtin = projv::BuiltinTools::NoShell;
        projv::CustomTool ct;
        ct.name = "show_places";
        ct.description = "cards";
        ct.parameters.push_back({"cards", "array", "cards array", true});
        ct.run = [](const std::string&) { return std::string("{\"ok\":true}"); };
        cfg.customTools.push_back(ct);
        projv::Harness h(cfg);
        h.onRequestBody = [&](const std::string& b) { bodies.push_back(b); };
        h.ask("hi");
        c.check(!bodies.empty() && bodies[0].find("show_places") != std::string::npos,
                "custom tool show_places is in the first request");
        c.check(!bodies.empty() && bodies[0].find("\"type\": \"array\"") != std::string::npos,
                "custom tool array parameter is in the schema");
    }

    // --- turnBlock: in every request, never stored ---------------------------
    {
        std::vector<std::string> bodies;
        projv::HarnessConfig cfg = ex::config(ws, argc, argv, [](const auto&) {
            projv::TestReply r;
            r.text = "ok";
            return r;
        });
        cfg.builtin = projv::BuiltinTools::NoShell;
        cfg.turnBlock = "[LOCATION] 31.10,121.62 (this turn)";
        projv::Harness h(cfg);
        h.onRequestBody = [&](const std::string& b) { bodies.push_back(b); };
        h.ask("hi");
        c.check(!bodies.empty() &&
                    bodies[0].find("[LOCATION] 31.10,121.62 (this turn)") != std::string::npos,
                "turnBlock: a host turn block is in the request");
        bool persisted = false;
        for (const projv::ChatItem& row : h.transcriptSince(0))
            if (row.text.find("this turn") != std::string::npos) persisted = true;
        c.check(!persisted, "turnBlock: never stored in the transcript");
    }

    return c.exitCode("platform_goal");
}
