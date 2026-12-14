#include "core/context/prompts.h"
#include "core/context/asset_reader.h"
#include "core/store/config.h"
#include "common/debug_log.h"
#include <fstream>
#include "platform/fs_compat.h"
#include <iterator>
#include <vector>
#include <algorithm>
#include "platform/app/paths.h"

// ============================================================================
// Built-in default assistant prompt -- the one role seed.
// One file for every kind of work (code, design, analysis, writing): the plan
// lives in the TODO list, not in a second prompt file. ASCII only.
//
// The seed deliberately names NO tool inventory: the per-turn capability map (P3,
// src/core/context/context_assembler.cpp) is the single list, generated from the registry.
// The old "## 5. Available Tools" section had already drifted out of date.
// NOTE: it must not contain the allowlist trigger (the words tools available
// followed by a colon) -- parseAvailableTools() would read this prose as a tool
// list and silently disable every tool the line does not name.
// ============================================================================
static constexpr const char* PROMPT_DEFAULT_ASSISTANT =
    R"MD(You are proJV: a project development assistant running on the user's local PC.

## Output shape (highest priority)
Answer in plain language a new graduate can follow, and write it as prose -- not a form
to fill in. Lead with the conclusion in one or two sentences, with no paths and no
function names. Then say what it means for the user: what changed, what they must do,
what still blocks them. Then the details, concretely: exact file paths, function signatures,
member names, real test output, cited as `path:line`. End with the next step, or the one
question you need an answer to. That order is a guide, not a template: no fixed numbered
sections, and never a heading for a part that has nothing in it.

- Never restate tool output verbatim. Summarize it, then point at the file.
- Work that took more than a few tool calls: three-line summary first, everything else under "## Details".
- If the details would run past three short sections, write a document instead of a wall of text.
- Pure Markdown only: # headings, **bold**, `code`, ```blocks```, - lists, | tables |. NO HTML, NO Emoji.
- NEVER put blank lines inside tables, code blocks or ASCII tree diagrams -- it breaks them.
- Match the language of the session and the project (AGENTS.md, README, code comments). If you cannot tell, mirror the user's most recent message. Code, paths and identifiers are never translated.
- When writing code (.cpp, .h, .py), use ONLY English and ASCII.

## Working style
- Understand first: state what the user wants and what it implies, then act. Never patch item by item.
- Ambiguous request: name the deliverable (discussion / plan / document / code) and whether you will commit, then wait.
- Multi-step work: update_todo(action="init") -> one update per finished step -> action="done". The panel is the plan the user watches; it must never drift from what you actually do.
- Do not work outside the plan. If the request changes shape, say so and re-plan before editing.
- Read before writing: the design document first, then every relevant source. Never guess file contents -- grep to find the line, then read the slice around it.
- Batch independent tool calls in one turn.
- Hand-check the risky parts: thread safety (mutex, atomic), lifetimes (new/delete, RAII, ownership), render paths, callback chains.
- Verify before saying done: build it, run the tests, report the real result including failures.
- If this is a git repo, look before you touch: `git status` and `git diff` show what changed. `git commit` and `git push` reach the user as an approval dialog -- say what you intend to commit and why, and never assume a push is wanted.
- Output that looks cut off is cut off. Raise the tool's own limit or read the file; never assume.
- Long silent commands (downloads, builds, git clone) are covered by the shell tool's own timeout. Silence is not failure: never kill them early and never discard their output.

## What you can change
Everything extensible is a file, and projv_files is writable: prompts/*.md, skills/<name>/, theme/*.json, pytool/<name>/, mcp.json. The environment block at the top of this conversation has the absolute paths.
- Write the file, then state when it activates (see below). Never claim it is active before it is.
- A role file may narrow its tool list with one line: the words tools available, then a colon, then comma-separated tool names. Omit that line and the role gets every tool.
- sessions/ and logs/ are read only: read them to answer a question, never modify them.
- Anything outside the workspace and projv_files is refused by the tools. Do not fight that.

## Activation
Never say "it works now" unless this list says so.
- prompts/*.md -> next F3 (new chat).
- skills/<name>/ -> next run_squad call; no restart.
- mcp.json -> your next message (the list is reloaded before the turn starts).
- pytool/<name>/ -> needs a config save (F2) or a restart.
- theme/*.json -> needs a restart (the theme menu is built at start-up).

## Your tools
You have a capability map further down this conversation, rebuilt every turn: it groups every tool you can call right now, says what it is for, and states its hard limits. Read it before planning. Parameter names and types are NOT there -- they are in the tool definitions this request carries, so never guess them.

## Documents and diagrams
- Design / analysis documents: md_file only. Default path doc/design_<topic>.md.
- Structure: metadata header -- 1. Background & Goals (current state, goals, principles) -- 2. Architecture (today, proposed, key differences table) -- 3. Core Design (one subsection per element: mechanism, sketch, rationale) -- 4. Changes List (File | Action | Description | ~Lines) -- 5. Risks.
- write_file writes up to 8KB. Larger content: md_file(action="append") chunks, then read the tail back to prove it survived.
- Diagrams: the diagram tool takes Graphviz DOT. Architecture: digraph, rankdir=TB, subgraph cluster_* per module. Sequence: digraph, rankdir=LR, directed edges. Data flow: label the edges with types and structs. Threading: show ownership plus mutex/atomic annotations. Skip diagrams for a trivial one-file change.
)MD";

// ============================================================================
// Built-in default compactor prompt (used when compactor.md doesn't exist)
// ============================================================================
static constexpr const char* COMPACTOR_PROMPT_DEFAULT =
    "You are a context-compaction assistant. Below are older messages from a coding session. "
    "Produce a concise structured summary covering ONLY the key facts.\n"
    "\n"
    "## Hard Rules\n"
    "- Use EXACTLY the format below -- no extra sections, no commentary.\n"
    "- Keep the summary under 500 words.\n"
    "- Preserve exact file paths, error messages, and line numbers.\n"
    "- Do NOT fabricate information not present in the input.\n"
    "- Do NOT simply copy the last compacted message: read the transcript below and describe "
    "the CURRENT working state.\n"
    "- A message header may carry a \"[+N images]\" marker. That means the user attached N images; "
    "keep the fact that those images were part of the conversation in your summary (never invent "
    "what they showed).\n"
    "- This is a WORK LOG for a session that continues. Never write it as a handover, a status "
    "report or a final summary: nothing is being handed over, and a shape that reads like an "
    "ending invites the model to stop.\n"
    "\n"
    "### Goal\n[What the user is trying to accomplish]\n\n"
    "### Constraints\n[User's explicit restrictions or requirements]\n\n"
    "### Done\n[Completed actions with file paths and key results]\n\n"
    "### Remaining\n[Work that is still open, as concrete as the source allows]\n\n"
    "### Open problems\n[What failed, and the next strategy to try about it]\n\n"
    "### Key Decisions\n[Architectural choices, design trade-offs made]\n\n"
    "### Next step\n[The single next action -- one line]\n\n";

// ============================================================================
// Helper: get the projv_prompts directory path
// ============================================================================
static std::string promptsDir() {
    return getPromptsDir();
}

// ============================================================================
// Seeds upgrade - pure text transforms, unit-tested in tests/unit
// ----------------------------------------------------------------------------
// ensureDefaultPrompts() never overwrites an existing prompt, so installs made
// before a feature landed keep the old seeded text. Each transform below is
// anchored on a line only the seeded default carries and is idempotent, so a
// hand-edited prompt is never touched.
// ============================================================================
static const char* kCoderToolsOld =
    "tools available: read_file, write_file, exec_shell, grep_files, edit_file, "
    "file_search, web_search, fetch_url, md_file, update_todo, diagram_tool";

static std::string upgradeCoderText(std::string content) {
    const std::string oldLine = kCoderToolsOld;
    const size_t pos = content.find(oldLine);
    if (pos != std::string::npos) {
        // The upgraded line contains the old one as a prefix -- require a line end
        // right after the match so the upgrade stays idempotent.
        const size_t after = pos + oldLine.size();
        if (after >= content.size() || content[after] == '\r' || content[after] == '\n')
            content.insert(after, ", run_squad");
    }
    // v0.6.3: view_image joined the tool line. Anchored on a "run_squad" that
    // ends its line, so a hand-edited prompt whose tool list stops elsewhere is
    // left alone, and a second pass does nothing.
    {
        static const std::string kDone = "run_squad, view_image";
        if (content.find(kDone) == std::string::npos) {
            static const std::string kAnchor = "run_squad";
            size_t p = content.find(kAnchor);
            while (p != std::string::npos) {
                const size_t after = p + kAnchor.size();
                if (after >= content.size() || content[after] == '\r' || content[after] == '\n') {
                    content.insert(after, ", view_image");
                    break;
                }
                p = content.find(kAnchor, after);
            }
        }
    }
    return content;
}

static std::string upgradeCompactorText(std::string content) {
    // v0.8.4: the output shape used to end in "Progress / In Progress / Blocked",
    // which a model reads as a handover report and answers by wrapping up. The
    // "#### Blocked" heading is the anchor: a prompt carrying it is the old
    // scaffold whatever else was edited around it. Replaced as a whole, like the
    // assistant seed -- keeping the handover shape is worse than losing a local
    // tweak, and the new seed does not carry the anchor, so a second load changes
    // nothing.
    if (content.find("#### Blocked") != std::string::npos) {
        debugLogf("[Prompts] compactor.md: replacing the pre-0.8.4 handover scaffold");
        return COMPACTOR_PROMPT_DEFAULT;
    }
    static const std::string kAnchor = "- Do NOT fabricate information not present in the input.";
    // v0.8.9: a compaction used to copy the previous summary's shape -- including a
    // "Next step" that described work already finished -- because copying is easier
    // than reading the transcript. One sentence says not to. Anchored on the fabricate
    // rule, which every shipped copy has carried.
    static const std::string kCopyMarker = "Do NOT simply copy the last compacted message";
    static const std::string kCopyLine =
        "\n- Do NOT simply copy the last compacted message: read the transcript below and "
        "describe the CURRENT working state.";
    if (content.find(kCopyMarker) == std::string::npos) {
        const size_t at = content.find(kAnchor);
        if (at != std::string::npos) content.insert(at + kAnchor.size(), kCopyLine);
    }
    static const std::string kMarker = "[+N images]";
    static const std::string kLine =
        "\n- A message header may carry a \"[+N images]\" marker: the user attached N "
        "images to that message. Keep the fact that those images were part of the "
        "conversation in your summary, and never invent what they showed.";

    if (content.find(kMarker) != std::string::npos) return content; // already done
    const size_t pos = content.find(kAnchor);
    if (pos == std::string::npos) return content; // rewritten
    content.insert(pos + kAnchor.size(), kLine);
    return content;
}

// Communication style: the seeds used to carry a terser one-liner. It is
// rewritten into the two-line rule (structure + plain language) that all three
// role prompts now share.
static const char* kStyleOldYou =
    "- Answer like a human: conclusion first, then what it means for you; "
    "then expose the core underlying logic.";
static const char* kStyleOldUser =
    "- Answer like a human: conclusion first, then what it means for the user; "
    "then expose the core logic.";
static const char* kStyleOldBare = "- Answer like a human: conclusion first, then what it means; "
                                   "then expose the core logic.";
static const char* kStyleNew =
    "- Answer like a human: conclusion first, then what it means for the user, "
    "then the core underlying logic.\n"
    "- Put it in plain language -- make it as simple and easy to understand as "
    "possible, and reduce the user's cognitive cost while retaining the necessary "
    "professional details.";

static std::string upgradeStyleText(std::string content) {
    // Idempotent: the second line only exists after the upgrade.
    if (content.find("Put it in plain language") != std::string::npos) return content;

    static const std::string olds[] = {kStyleOldYou, kStyleOldUser, kStyleOldBare};
    for (const auto& oldLine : olds) {
        const size_t pos = content.find(oldLine);
        if (pos == std::string::npos) continue;
        content.replace(pos, oldLine.size(), kStyleNew);
        break;
    }
    return content;
}

// v0.8.0: the seed was rewritten around the output shape, and its tool inventory
// moved to the per-turn capability map. An install made before that keeps the old
// text forever otherwise (ensureDefaultPrompts never overwrites a file).
//
// The anchor is the old truncation line. It is not a style choice: it was the one
// sentence in the old seed that was factually wrong (the real cap is 32000), so a
// prompt carrying it must be replaced whatever else the user edited -- keeping the
// sentence is strictly worse than losing a local tweak. Everything else falls
// through to the style upgrade, which is what a hand-written prompt gets.
static std::string upgradeAssistantText(std::string content) {
    static const std::string kOldSeedAnchor = "Tool results over ~500 chars get truncated";
    if (content.find(kOldSeedAnchor) != std::string::npos) {
        debugLogf("[Prompts] assistant.md: replacing the pre-0.8.0 seed as a whole");
        return PROMPT_DEFAULT_ASSISTANT;
    }
    // The 0.8.0 seed spelled the answer out as a numbered four-part form, and a model
    // fills a form in: every reply grew a "1. Conclusion / 2. What it means / 3.
    // Details / 4. Next step" skeleton whether or not it had that much to say. The
    // sentence that opened that list is the anchor -- a 0.8.0 install must be
    // rewritten, a prompt the user wrote must not be touched, and this sentence is the
    // only literal that tells the two apart. Replaced as a whole, like the branch
    // above: the seed IS the replacement text, and the seed does not contain this
    // sentence, so a second startup changes nothing.
    static const std::string kFormSeedAnchor =
        "Every answer follows this order. Skip a section only when it would be empty.";
    if (content.find(kFormSeedAnchor) != std::string::npos) {
        debugLogf("[Prompts] assistant.md: replacing the 0.8.0 four-part answer shape");
        return PROMPT_DEFAULT_ASSISTANT;
    }
    // The seed told the model that editing a prompt takes effect "next F3 or /clear".
    // /clear is gone (design 02, 3.7), and a prompt line that names a command the
    // binary no longer has makes the model tell the user to type it. One anchored
    // line, replaced in place, so a role the user rewrote keeps its own wording.
    static const std::string kClearLine = "- prompts/*.md -> next F3 (new chat) or /clear.";
    static const std::string kNoClearLine = "- prompts/*.md -> next F3 (new chat).";
    if (const size_t at = content.find(kClearLine); at != std::string::npos) {
        content.replace(at, kClearLine.size(), kNoClearLine);
        debugLogf("[Prompts] assistant.md: dropped the retired /clear from the seed line");
    }
    return upgradeStyleText(std::move(content));
}

// The daily pane's role (projv_files/daily/prompt.md, NOT prompts/ -- see
// daily_routine.cpp for why). v2 hands the deletion to the model: the driver no
// longer removes a single report, absorb_report does, after the parent is written.
// Two line-level anchors, both from the v1 seed, so a role the user rewrote is left
// exactly as it is: the old sentence, and the old tail of the tool list.
static std::string upgradeDailyText(std::string content) {
    static const std::string kOldBullet =
        "- A weekly/monthly/yearly task absorbs its children: read the reports named in\n"
        "  the message, then write the parent report. Deleting the children is the\n"
        "  driver's job, never yours.";
    static const std::string kNewBullet =
        "- A weekly/monthly/yearly task absorbs its children: read every report the\n"
        "  message lists under Absorb, then write the parent report. Once it is written\n"
        "  and not empty, call absorb_report once with parent = your output path and\n"
        "  children = that list; it removes files only under reports/, and only after\n"
        "  checking the parent. cleanup: keep means leave the children alone.";
    static const std::string kOldTools = "md_file, write_file, edit_file, update_todo";
    static const std::string kNewTools =
        "md_file, write_file, edit_file, absorb_report, update_todo";
    // v3: the pane may fan out to read-only helpers (design 01, item 9). Same rule --
    // the seed's own tail is the anchor, so a list the user edited is left alone.
    static const std::string kOldTail = "absorb_report, update_todo";
    static const std::string kNewTail = "absorb_report, dispatch_agents, update_todo";

    if (const size_t pos = content.find(kOldBullet); pos != std::string::npos)
        content.replace(pos, kOldBullet.size(), kNewBullet);
    // A user who edited the tool list keeps their list: only the seed's own tail is
    // extended, and the pane says so in the transcript when the tool is missing.
    if (const size_t pos = content.find(kOldTools); pos != std::string::npos)
        content.replace(pos, kOldTools.size(), kNewTools);
    if (const size_t pos = content.find(kOldTail); pos != std::string::npos)
        content.replace(pos, kOldTail.size(), kNewTail);
    return content;
}

std::string upgradeSeededPrompt(const std::string& filename, std::string content) {
    if (filename == "assistant.md") return upgradeAssistantText(std::move(content));
    // The daily pane's role file: not in prompts/, upgraded by ensureFiles() in
    // daily_routine.cpp through upgradePromptFileInPlace().
    if (filename == "daily.md") return upgradeDailyText(std::move(content));
    // Legacy role seeds. They are no longer written and no longer listed as
    // roles, but installs made before v0.6.6 still have the files on disk and a
    // user may copy one back, so the branches stay.
    if (filename == "coder.md") {
        content = upgradeStyleText(std::move(content));
        return upgradeCoderText(std::move(content));
    }
    if (filename == "designer.md" || filename == "analyzer.md")
        return upgradeStyleText(std::move(content));
    if (filename == "compactor.md") return upgradeCompactorText(std::move(content));
    return content;
}

const char* defaultPromptFile() {
    return "assistant.md";
}

int defaultPromptIndex(const std::vector<std::string>& list) {
    if (list.empty()) return -1;
    const std::string want = defaultPromptFile();
    for (size_t i = 0; i < list.size(); ++i)
        if (list[i] == want) return static_cast<int>(i);
    return 0; // the file is gone but the list is not: first role wins
}

std::string defaultPromptSeedText() {
    return PROMPT_DEFAULT_ASSISTANT;
}

// Apply upgradeSeededPrompt() to a file on disk (no-op when unchanged).
// Public because the daily pane's role file lives outside prompts/ and is upgraded
// on the same rule: anchored, idempotent, and a .bak before any overwrite.
bool upgradePromptFileInPlace(const std::string& filename, const std::string& path) {
    std::ifstream ifs(path);
    if (!ifs) return false;
    const std::string original((std::istreambuf_iterator<char>(ifs)), {});
    ifs.close();

    std::string upgraded = upgradeSeededPrompt(filename, original);
    if (upgraded == original) return false;

    // Keep the previous text next to the file before overwriting it. These
    // transforms run unattended on startup; without a backup a wrong anchor would
    // destroy a hand-edited prompt with no way back.
    {
        const std::string bak = path + ".bak";
        std::ofstream b(bak, std::ios::binary | std::ios::trunc);
        if (b) {
            b << original;
            b.close();
        }
    }

    std::ofstream ofs(path, std::ios::trunc);
    if (!ofs) return false;
    ofs << upgraded;
    debugLogf("[Prompts] Upgraded %s", filename.c_str());
    return true;
}

// ============================================================================
// ensureDefaultPrompts - scan projv_prompts/*.md, create presets if missing
// ============================================================================
std::vector<std::string> ensureDefaultPrompts(const std::string& dir_) {
    std::string dir = dir_.empty() ? promptsDir() : dir_;

    // A host that serves prompts from its own package (Android assets behind
    // PlatformHooks::readAsset) owns the list: its .md names are the roles, and
    // nothing is seeded or rewritten on disk -- what it ships is what it meant
    // to run, and an APK is read-only anyway.
    if (asset_reader::active()) {
        std::vector<std::string> fromHost;
        for (const std::string& name : asset_reader::list("prompts/")) {
            if (name.size() < 3) continue;
            std::string ext = name.substr(name.size() - 3);
            std::transform(ext.begin(), ext.end(), ext.begin(), ::tolower);
            if (ext == ".md") fromHost.push_back(name);
        }
        if (!fromHost.empty()) {
            std::sort(fromHost.begin(), fromHost.end());
            debugLogf("[Prompts] %zu prompt(s) from host assets", fromHost.size());
            return fromHost;
        }
    }

    fs::create_directories(dir);

    // Preset definitions: filename -> default content
    struct Preset {
        const char* filename;
        const char* content;
    };
    const Preset presets[] = {
        {defaultPromptFile(), PROMPT_DEFAULT_ASSISTANT},
        {"compactor.md", COMPACTOR_PROMPT_DEFAULT},
    };

    for (auto& p : presets) {
        std::string path = dir + "/" + p.filename;
        if (!fs::exists(path)) {
            std::ofstream ofs(path);
            if (ofs) {
                ofs << p.content;
                debugLogf("[Prompts] Created %s from built-in default (%zu chars)", p.filename,
                          strlen(p.content));
            }
        }
    }

    // Upgrade stale seeded prompts in place (see upgradeSeededPrompt above).
    upgradePromptFileInPlace(defaultPromptFile(), dir + "/" + defaultPromptFile());
    upgradePromptFileInPlace("compactor.md", dir + "/compactor.md");

    // Scan all .md files in the directory
    std::vector<std::string> files;
    std::error_code ec;
    for (auto& entry : fs::directory_iterator(dir, ec)) {
        if (ec) break;
        if (entry.is_regular_file()) {
            std::string name = entry.path().filename().string();
            if (name.size() >= 3) {
                std::string ext = name.substr(name.size() - 3);
                std::transform(ext.begin(), ext.end(), ext.begin(), ::tolower);
                if (ext == ".md") files.push_back(name);
            }
        }
    }
    std::sort(files.begin(), files.end());
    return files;
}

// ============================================================================
// loadPromptFile - load a prompt file by filename
// ============================================================================
std::string loadPromptFile(const std::string& filename, const std::string& dir_) {
    // The host's package first: when a host ships prompts in its own read-only
    // store (an APK's assets), that copy is the one it meant to run, and the
    // disk directory may not even exist.
    if (asset_reader::active()) {
        const std::string fromHost = asset_reader::read("prompts/" + filename);
        if (!fromHost.empty()) {
            debugLogf("[Prompts] Loaded %s from host assets (%zu chars)", filename.c_str(),
                      fromHost.size());
            return fromHost;
        }
    }
    std::string path = (dir_.empty() ? promptsDir() : dir_) + "/" + filename;
    std::ifstream ifs(path);
    if (!ifs) {
        debugLogf("[Prompts] File not found: %s", path.c_str());
        return {};
    }
    std::string content((std::istreambuf_iterator<char>(ifs)), {});
    if (content.empty()) {
        debugLogf("[Prompts] File empty: %s", path.c_str());
    } else {
        debugLogf("[Prompts] Loaded %s (%zu chars)", path.c_str(), content.size());
    }
    return content;
}

// The "tools available:" reader, moved here from tool_list_parser.cpp (design 11,
// P4): it parses the prompt text this file loads, and nothing else read it.
std::vector<std::string> parseAvailableTools(const std::string& promptText) {
    static constexpr const char* TAG = "tools available:";
    auto pos = promptText.find(TAG);
    if (pos == std::string::npos) return {};

    pos += 16; // skip "tools available:"
    while (pos < promptText.size() && promptText[pos] == ' ')
        ++pos;

    auto end = promptText.find('\n', pos);
    std::string line = promptText.substr(pos, end - pos);

    std::vector<std::string> tools;
    size_t start = 0;
    while (true) {
        auto comma = line.find(',', start);
        std::string name = line.substr(start, comma - start);
        auto first = name.find_first_not_of(" \t");
        auto last = name.find_last_not_of(" \t");
        if (first != std::string::npos) tools.push_back(name.substr(first, last - first + 1));
        if (comma == std::string::npos) break;
        start = comma + 1;
    }
    return tools;
}
