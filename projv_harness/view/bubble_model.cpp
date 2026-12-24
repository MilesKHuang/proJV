// proJV TUI -- bubble model implementation (1:1 port of legacy derivation logic)
#include "view/bubble_model.h"

#include "json.hpp"

#include <cstdio>
#include <string>

namespace bubble_model {

std::pair<std::string, std::string> formatToolMsg(const Message& msg) {
    if (!msg.toolCalls.empty()) {
        // Compact per-tool display: one line per tool with key arg only.
        std::string d;
        for (size_t i = 0; i < msg.toolCalls.size(); ++i) {
            if (i > 0) d += "\n";
            const auto& tc = msg.toolCalls[i];
            d += tc.name;
            // Try to extract the key argument (path/file/command/pattern).
            try {
                auto args = nlohmann::json::parse(tc.arguments);
                if (tc.name == "read_file" || tc.name == "write_file")
                    d += ": " + args.value("path", args.value("file", "?"));
                else if (tc.name == "exec_shell" || tc.name == "shell")
                    d += ": " + args.value("command", "?");
                else if (tc.name == "edit_file")
                    d += ": " + args.value("path", "?");
                else if (tc.name == "grep_files")
                    d += ": " + args.value("pattern", "?");
                else if (tc.name == "file_search")
                    d += ": " + args.value("query", "?");
            } catch (...) {
                // Fallback: raw args truncated.
                std::string a = tc.arguments;
                if (a.size() > 60) a = a.substr(0, 57) + "...";
                d += ": " + a;
            }
        }
        return {"tool_call", d};
    }

    // role == "tool" -- compact summary with optional detail toggle.
    {
        std::string d;
        size_t byteCount = msg.content.size();
        if (msg.name == "read_file" || msg.name == "file_search" || msg.name == "grep_files") {
            int lineCount = 0;
            for (char c : msg.content)
                if (c == '\n') ++lineCount;
            char buf[128];
            snprintf(buf, sizeof(buf), "%s (%d lines, %zu bytes)", msg.name.c_str(), lineCount,
                     byteCount);
            d = buf;
        } else {
            char buf[96];
            snprintf(buf, sizeof(buf), "%s (%zu bytes)", msg.name.c_str(), byteCount);
            d = buf;
        }
        // Append first line of content for "done X" feel.
        std::string firstLine = msg.content.substr(0, msg.content.find('\n'));
        if (firstLine.size() > 80) firstLine = firstLine.substr(0, 77) + "...";
        if (!firstLine.empty()) d += "  -> " + firstLine;
        return {"tool_result", d};
    }
}

std::vector<Bubble> deriveBubbles(const Message& msg, const std::set<std::string>& knownRoles) {
    std::vector<Bubble> out;

    // Skip system messages (visual noise; /workspace special-cased).
    if (msg.role == "system") {
        // Show context compaction markers.
        if (msg.content.find("[Earlier work, summarized:") != std::string::npos) {
            // Design 02, 3.5: the notice is ONE line and the summary is the body it
            // stands for -- the shape a folded row opens. A front-end that has no fold
            // draws `content`, which is the honest one-liner.
            Bubble cb;
            cb.role = "system";
            const size_t split = msg.content.find("\n\n");
            cb.content = split == std::string::npos ? msg.content : msg.content.substr(0, split);
            cb.body = split == std::string::npos ? std::string() : msg.content.substr(split + 2);
            out.push_back(cb);
        }
        // Only show system messages that look like workspace output.
        else if (msg.content.find("[Workspace]") != std::string::npos) {
            Bubble cb;
            cb.role = "system";
            cb.content = msg.content;
            out.push_back(cb);
        }
        // /undo and /restore repersist their result as a system message. It is
        // written on purpose for two readers: the model must stop assuming the
        // reverted edits still exist, and the user must see that it happened.
        // Without this branch the whole feature is silent.
        else if (msg.content.find("[Snapshot]") != std::string::npos) {
            Bubble cb;
            cb.role = "system";
            cb.content = msg.content;
            out.push_back(cb);
        }
        return out;
    }

    // Tool messages: assistant with tool_calls -> tool_call, role=="tool" -> tool_result.
    if (!msg.toolCalls.empty() || msg.role == "tool") {
        auto [role, display] = formatToolMsg(msg);

        // V4 thinking: prepend a collapsible thinking bubble.
        if (msg.role == "assistant" && !msg.reasoningContent.empty()) {
            Bubble thinkBubble;
            thinkBubble.role = "assistant";
            thinkBubble.hasReasoning = true;
            thinkBubble.reasoningText = msg.reasoningContent;
            thinkBubble.content.clear();
            out.push_back(thinkBubble);
        }

        // If this is an assistant with tool_calls AND text content, push the
        // text as a separate assistant bubble BEFORE the tool_call bubble.
        if (!msg.toolCalls.empty() && msg.role == "assistant" && !msg.content.empty()) {
            Bubble textBubble;
            textBubble.role = "assistant";
            textBubble.content = msg.content;
            out.push_back(textBubble);
        }

        // Tool call/result bubble. `content` is the compact one-liner; for a
        // result the full text rides along in `body` so a front-end that folds
        // the row has something to open.
        Bubble cb;
        cb.role = role;
        cb.content = display;
        if (msg.role == "tool") {
            cb.body = msg.content;
            cb.durationMs = msg.durationMs;
        }
        out.push_back(cb);

        // A file-writing tool carries the unified diff of what it changed. It
        // gets its own bubble so the tool block keeps its short summary, and it
        // must be pushed here (after the result, before the return) or it never
        // reaches the screen. "diff" is the marker -- no extra Bubble field.
        if (msg.role == "tool" && !msg.diff.empty()) {
            Bubble d;
            d.role = "diff";
            d.content = msg.diff;
            out.push_back(d);
        }
        return out;
    }

    // Regular messages: user / assistant.
    if (msg.role == "assistant" && !msg.reasoningContent.empty()) {
        Bubble thinkBubble;
        thinkBubble.role = "assistant";
        thinkBubble.hasReasoning = true;
        thinkBubble.reasoningText = msg.reasoningContent;
        thinkBubble.content.clear();
        out.push_back(thinkBubble);
    }
    Bubble cb;
    cb.role = msg.role;
    cb.content = msg.content;
    cb.synthetic = msg.synthetic;
    cb.squadRunId = msg.squadRunId;
    // Vision: list the attached images under the user's text, e.g.
    //   "what is this?\n[Image] a.png\n[Image] b.png"
    if (msg.role == "user" && !msg.images.empty()) {
        for (const auto& img : msg.images) {
            cb.imagePaths.push_back(img.path); // the Studio's thumbnail source
            std::string name = img.path;
            const size_t sep = name.find_last_of("/\\");
            if (sep != std::string::npos) name = name.substr(sep + 1);
            if (name.empty()) name = "(inline image)";
            if (!cb.content.empty()) cb.content += "\n";
            cb.content += "[Image] " + name;
        }
    }
    // Squad role projections are plain assistant messages tagged with a role
    // prefix: "**[<name>]** ..." or "**[<name> vote]** ...". A prefix is treated
    // as a speaker ONLY when <name> is in the registry (knownRoles), so ordinary
    // bold markdown like "**[Note]**" is never misread. No name is hard-coded.
    if (msg.role == "assistant" && !knownRoles.empty() && cb.content.rfind("**[", 0) == 0) {
        size_t close = cb.content.find("]** ", 3); // "]** " is 4 chars
        if (close != std::string::npos) {
            std::string name = cb.content.substr(3, close - 3);
            bool isVote = false;
            if (name.size() > 5 && name.compare(name.size() - 5, 5, " vote") == 0) {
                isVote = true;
                name = name.substr(0, name.size() - 5);
            }
            if (knownRoles.count(name)) {
                cb.speaker = name;
                cb.isVote = isVote;
                cb.content = cb.content.substr(close + 4); // skip "]** "
            }
        }
    }
    out.push_back(cb);
    return out;
}

} // namespace bubble_model
