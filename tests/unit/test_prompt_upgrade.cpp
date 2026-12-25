// Tests for the prompt-seed upgrades (prompts_loader.cpp).
// These transforms run on every startup against projv_files/prompts/*.md, so
// they must be idempotent and must never touch a hand-edited prompt.
#include "doctest.h"

#include "core/context/prompts.h"

#include <string>

namespace {

const char* kOldCoderLine =
    "tools available: read_file, write_file, exec_shell, grep_files, edit_file, "
    "file_search, web_search, fetch_url, md_file, update_todo, diagram_tool";

std::string coderWith(const std::string& toolsLine) {
    return std::string("# coder\n\n## 3. Available Tools\n") + toolsLine + "\n\n- tail\n";
}

} // namespace

TEST_CASE("prompt upgrade: old coder tool list gains run_squad exactly once") {
    const std::string oldText = coderWith(kOldCoderLine);
    const std::string once = upgradeSeededPrompt("coder.md", oldText);

    CHECK(once != oldText);
    CHECK(once.find(std::string(kOldCoderLine) + ", run_squad, view_image\n") != std::string::npos);

    // Idempotent: the upgraded line starts with the old one, so a naive
    // find() would append a second run_squad. It must not.
    const std::string twice = upgradeSeededPrompt("coder.md", once);
    CHECK(twice == once);
    CHECK(twice.find("run_squad, run_squad") == std::string::npos);

    // Count occurrences of the suffix.
    size_t pos = 0, hits = 0;
    while ((pos = twice.find("run_squad", pos)) != std::string::npos) {
        ++hits;
        pos += 9;
    }
    CHECK(hits == 1);
}

TEST_CASE("prompt upgrade: an install that already has run_squad gains view_image once") {
    const std::string withRun = coderWith(std::string(kOldCoderLine) + ", run_squad");
    const std::string up = upgradeSeededPrompt("coder.md", withRun);

    CHECK(up.find("run_squad, view_image\n") != std::string::npos);
    CHECK(upgradeSeededPrompt("coder.md", up) == up); // idempotent
    CHECK(up.find("view_image, view_image") == std::string::npos);
}

TEST_CASE("prompt upgrade: a hand-edited tool list is left alone") {
    const std::string custom = coderWith("tools available: read_file, md_file");
    CHECK(upgradeSeededPrompt("coder.md", custom) == custom);

    // Same list plus something the user added by hand.
    const std::string extended = coderWith(std::string(kOldCoderLine) + ", my_tool");
    CHECK(upgradeSeededPrompt("coder.md", extended) == extended);
}

TEST_CASE("prompt upgrade: the pre-0.8.0 assistant seed is replaced as a whole") {
    // The old seed carried a wrong tool-result cap (500, real cap 32000) and a
    // hand-written tool inventory. Both are gone from the new text, so a whole
    // replacement is the only correct upgrade -- a line-level patch would leave
    // the inventory behind.
    std::string oldSeed =
        "# old assistant\n\n## 1. Hard Rules\n"
        "- Tool results over ~500 chars get truncated. Use exec_shell for full output.\n"
        "## 5. Available Tools\n"
        "tools available: read_file, write_file, exec_shell\n";

    const std::string once = upgradeSeededPrompt("assistant.md", oldSeed);
    CHECK(once == defaultPromptSeedText());
    // Idempotent: the upgraded file is the current seed, so a second pass is a no-op.
    const std::string twice = upgradeSeededPrompt("assistant.md", once);
    CHECK(twice == once);
}

TEST_CASE("prompt upgrade: the 0.8.0 four-part form seed is replaced as a whole") {
    // The 0.8.0 seed spelled the answer out as a numbered list, and a model fills a
    // form in. The upgrade is keyed on the sentence that opened that list, not on the
    // numbering: the numbering is what a hand-written prompt may also use.
    const std::string formSeed =
        "You are a helper.\n\n## Output shape (highest priority)\n"
        "Every answer follows this order. Skip a section only when it would be empty.\n"
        "1. Conclusion -- one or two sentences.\n"
        "2. What it means for the user -- what changed.\n"
        "3. Details -- exact paths.\n"
        "4. Next step -- one action.\n";

    const std::string once = upgradeSeededPrompt("assistant.md", formSeed);
    CHECK(once == defaultPromptSeedText());
    CHECK(once.find("1. Conclusion") == std::string::npos);
    // Idempotent: the seed it was replaced with does not carry the anchor.
    CHECK(upgradeSeededPrompt("assistant.md", once) == once);
}

TEST_CASE("prompt upgrade: a hand-written numbered shape without the seed sentence stays") {
    // Only the seed's own literal triggers the whole-file replacement. Losing a
    // hand-written prompt is far worse than answering in four parts for one more
    // install, so anything less specific is left to the style upgrade.
    const std::string custom =
        "# my role\n\n## Output shape\n1. Conclusion -- short.\n2. What it means -- detail.\n";
    const std::string up = upgradeSeededPrompt("assistant.md", custom);
    CHECK(up.find("1. Conclusion") != std::string::npos);
    CHECK(up.find("2. What it means") != std::string::npos);
    CHECK(up != defaultPromptSeedText());
}

TEST_CASE("prompt upgrade: a hand-written assistant prompt only gets the style fix") {
    const std::string custom =
        "# my role\n\n## Hard Rules\n- Answer like a human: conclusion first, then what it means; "
        "then expose the core logic.\n\n- keep me\n";
    const std::string up = upgradeSeededPrompt("assistant.md", custom);
    CHECK(up != custom);
    CHECK(up.find("Put it in plain language") != std::string::npos);
    CHECK(up.find("- keep me") != std::string::npos); // not replaced wholesale
    CHECK(up != defaultPromptSeedText());
    CHECK(upgradeSeededPrompt("assistant.md", up) == up);
}

TEST_CASE("prompt upgrade: compactor gains the image marker instruction once") {
    const std::string oldText =
        "# compactor\n\n- Do NOT fabricate information not present in the input.\n"
        "- Keep it short.\n";

    const std::string once = upgradeSeededPrompt("compactor.md", oldText);
    CHECK(once != oldText);
    CHECK(once.find("[+N images]") != std::string::npos);
    // Inserted after the anchor line, before "- Keep it short."
    CHECK(once.find("- Do NOT fabricate") < once.find("[+N images]"));
    CHECK(once.find("[+N images]") < once.find("- Keep it short."));

    const std::string twice = upgradeSeededPrompt("compactor.md", once);
    CHECK(twice == once);
}

// The old scaffold ended in "Progress / In Progress / Blocked", which reads to a
// model like a handover report. An install made before 0.8.4 keeps that file
// forever otherwise (ensureDefaultPrompts never overwrites), so the shape is
// replaced as a whole -- while a rewritten prompt with no anchor is left alone.
TEST_CASE("prompt upgrade: the old handover scaffold is replaced") {
    const std::string oldText =
        "# compactor\n\n### Progress\n#### Done\n[a]\n#### In Progress\n[b]\n"
        "#### Blocked\n[c]\n\n### Next step\n[d]\n";
    const std::string up = upgradeSeededPrompt("compactor.md", oldText);
    CHECK(up != oldText);
    CHECK(up.find("#### Blocked") == std::string::npos);
    CHECK(up.find("### Remaining") != std::string::npos);
    CHECK(up.find("WORK LOG") != std::string::npos);
    // Idempotent: the replacement does not carry the anchor.
    CHECK(upgradeSeededPrompt("compactor.md", up) == up);
}

TEST_CASE("prompt upgrade: a rewritten compactor prompt is left alone") {
    const std::string custom = "# my compactor\n\nDo whatever you want.\n";
    CHECK(upgradeSeededPrompt("compactor.md", custom) == custom);
}

TEST_CASE("prompt upgrade: unknown filenames pass through untouched") {
    const std::string text = coderWith(kOldCoderLine);
    CHECK(upgradeSeededPrompt("designer.md", text) == text);
    CHECK(upgradeSeededPrompt("anything.md", text) == text);
}

// The daily pane's role (projv_files/daily/prompt.md) is not in prompts/, but it is
// seeded and upgraded by the same rule: two anchors from the v1 text, nothing else.
TEST_CASE("prompt upgrade: the daily role gains absorb_report once") {
    const std::string v1 =
        "# daily\n\n"
        "- A weekly/monthly/yearly task absorbs its children: read the reports named in\n"
        "  the message, then write the parent report. Deleting the children is the\n"
        "  driver's job, never yours.\n"
        "\n"
        "tools available: read_file, list_dir, grep_files, file_search, web_search, "
        "fetch_url, md_file, write_file, edit_file, update_todo\n";

    const std::string once = upgradeSeededPrompt("daily.md", v1);
    CHECK(once != v1);
    CHECK(once.find("absorb_report") != std::string::npos);
    CHECK(once.find("driver's job") == std::string::npos);
    // The tool is added inside the list, not appended after the newline.
    CHECK(once.find("update_todo\n") != std::string::npos);
    CHECK(once.find(", update_todo, absorb_report") == std::string::npos);

    // Idempotent: both anchors are gone from the upgraded text.
    CHECK(upgradeSeededPrompt("daily.md", once) == once);
    // The new name sits inside the list, after the tools it already named (the
    // bullet above mentions the tool too, so the comparison starts at the line).
    const size_t toolsLine = once.find("tools available:");
    REQUIRE(toolsLine != std::string::npos);
    CHECK(once.find("read_file", toolsLine) < once.find("absorb_report", toolsLine));
}

TEST_CASE("prompt upgrade: the daily role gains the read-only fan-out once") {
    // Design 01, item 9: the daily pane may hand a batch of questions to read-only
    // helpers. A prompt.md written before that gets the tool appended to the seed's
    // own tail; a list the user edited keeps exactly its tools (the case below).
    const std::string v2 =
        "# daily\n\n"
        "tools available: read_file, list_dir, grep_files, file_search, web_search, "
        "fetch_url, md_file, write_file, edit_file, absorb_report, update_todo\n";

    const std::string once = upgradeSeededPrompt("daily.md", v2);
    CHECK(once != v2);
    CHECK(once.find("absorb_report, dispatch_agents, update_todo") != std::string::npos);
    CHECK(upgradeSeededPrompt("daily.md", once) == once); // idempotent
}

TEST_CASE("prompt upgrade: a rewritten daily role is left alone") {
    const std::string custom = "# my daily\n\n- fetch the news\n- write brief.md\n";
    CHECK(upgradeSeededPrompt("daily.md", custom) == custom);

    // An edited tool list keeps the user's own tools and does not grow the new one.
    const std::string editedTools = "# my daily\n\ntools available: read_file, md_file, my_tool\n";
    CHECK(upgradeSeededPrompt("daily.md", editedTools) == editedTools);
}

TEST_CASE("prompt upgrade: another role's file never gets the daily rewrite") {
    const std::string body =
        "- A weekly/monthly/yearly task absorbs its children: read the reports named in\n"
        "  the message, then write the parent report. Deleting the children is the\n"
        "  driver's job, never yours.\n";
    // Same sentence, different file name: no branch claims it, so it stays.
    CHECK(upgradeSeededPrompt("reviewer.md", body) == body);
}

TEST_CASE("prompt upgrade: the seed stops telling the model about the retired /clear") {
    // Design 02, 3.7: the command is gone, so a seed line that names it makes the model
    // tell the user to type something the binary does not have. One anchored line, so a
    // role the user rewrote keeps its own wording.
    const std::string old =
        "# role\n\n- activation:\n- prompts/*.md -> next F3 (new chat) or /clear.\n"
        "- theme/*.json -> needs a restart.\n";
    const std::string now = upgradeSeededPrompt("assistant.md", old);
    CHECK(now.find("/clear") == std::string::npos);
    CHECK(now.find("- prompts/*.md -> next F3 (new chat).") != std::string::npos);
    CHECK(now.find("- theme/*.json -> needs a restart.") != std::string::npos);
    // Idempotent: the anchor is gone from the upgraded text.
    CHECK(upgradeSeededPrompt("assistant.md", now) == now);
}

TEST_CASE("prompt upgrade: the compactor is told not to copy the last summary") {
    // A compaction copied the previous summary's shape, including a "Next step" that
    // described work already finished. One sentence, inserted after the fabricate rule
    // -- an anchor every shipped copy has carried since the seed existed.
    const std::string old = "## Hard Rules\n"
                            "- Keep the summary under 500 words.\n"
                            "- Do NOT fabricate information not present in the input.\n"
                            "\n### Goal\n";
    const std::string once = upgradeSeededPrompt("compactor.md", old);
    CHECK(once.find("Do NOT simply copy the last compacted message") != std::string::npos);
    CHECK(once.find("CURRENT working state") != std::string::npos);
    // Still one line, still inside the rules, and the rest is untouched.
    CHECK(once.find("### Goal") != std::string::npos);
    CHECK(once.find("- Keep the summary under 500 words.\n- Do NOT fabricate") !=
          std::string::npos);

    // Idempotent, and a prompt without the anchor is left alone.
    CHECK(upgradeSeededPrompt("compactor.md", once) == once);
    const std::string mine = "# my compactor\n\n- write what matters\n";
    CHECK(upgradeSeededPrompt("compactor.md", mine) == mine);
}
