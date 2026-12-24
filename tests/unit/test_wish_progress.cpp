// Wish progress across a whole /wish session (design 05, P3-1).
//
// The rule: a pass counts as progress only when a WORK tool succeeded -- the
// bookkeeping tools (update_todo / wish_decide / wish_block / update_memory) change no
// work product, and a call that answered "Error: ..." did nothing. Two passes without
// real progress end the wish with the idle reason; real progress keeps it alive up to
// the 50-pass ceiling.
//
// Driven through the SDK's scripted responder, so each "pass" here is a real turn of
// the real loop: no API key, no network.
#include "doctest.h"

#include <projv/sdk.h>

#include <filesystem>
#include <string>
#include <vector>

namespace fs = std::filesystem;

namespace {

fs::path freshDir(const std::string& tag) {
    std::error_code ec;
    const fs::path p = fs::temp_directory_path(ec) / ("projv_wishprog_" + tag);
    fs::remove_all(p, ec);
    fs::create_directories(p, ec);
    return p;
}

// True when the last message of the conversation is a tool result: the model has
// already asked for its tool this pass and only has to close the turn.
bool lastIsTool(const std::vector<projv::TestMessage>& msgs) {
    return !msgs.empty() && msgs.back().role == "tool";
}

} // namespace

TEST_CASE("wish (sdk): a pass that only calls bookkeeping tools is not progress") {
    // Pass 1: wish_decide only (a bookkeeping tool, no work product). Pass 2: nothing
    // at all. Neither is work, and there is no checklist open, so the second pass ends
    // the wish with the idle reason -- under the old rule the wish_decide call was
    // progress and the loop ran on to the 50-pass ceiling.
    const fs::path dir = freshDir("todo_only");
    int passes = 0;
    projv::HarnessConfig cfg;
    cfg.workspace = dir.string();
    cfg.testResponder = [&passes](const std::vector<projv::TestMessage>& msgs) {
        projv::TestReply r;
        if (lastIsTool(msgs)) {
            r.text = "noted";
            return r;
        }
        ++passes;
        if (passes == 1)
            r.calls.push_back({"wish_decide", R"({"decision":"pick A"})"});
        else
            r.text = "nothing to do";
        return r;
    };
    projv::Harness h(cfg);
    REQUIRE(h.ok());
    std::string notices;
    h.onNotice = [&notices](const std::string& t) { notices += t + "\n"; };
    REQUIRE(h.activate(projv::Func::Wish, "goal"));
    h.waitIdle();

    CHECK(passes == 2); // it really stopped after two passes
    CHECK(notices.find("**Wish stopped** (idle: two passes without real progress)") !=
          std::string::npos);
    CHECK_FALSE(h.wish().active);

    std::error_code ec;
    fs::remove_all(dir, ec);
}

TEST_CASE("wish (sdk): a work tool that answers Error: did nothing either") {
    // Every pass calls a host tool that refuses with "Error: ...". A refused call is
    // not progress, so the wish ends idle after two passes, not at the ceiling.
    const fs::path dir = freshDir("error_tool");
    int toolCalls = 0;
    projv::HarnessConfig cfg;
    cfg.workspace = dir.string();
    cfg.customTools.push_back(projv::CustomTool{
        "tick", "always refuses", {}, [&toolCalls](const std::string&) {
            ++toolCalls;
            return std::string("Error: refused");
        }});
    cfg.testResponder = [](const std::vector<projv::TestMessage>& msgs) {
        projv::TestReply r;
        if (lastIsTool(msgs)) {
            r.text = "tried";
            return r;
        }
        r.calls.push_back({"tick", "{}"});
        return r;
    };
    projv::Harness h(cfg);
    REQUIRE(h.ok());
    std::string notices;
    h.onNotice = [&notices](const std::string& t) { notices += t + "\n"; };
    REQUIRE(h.activate(projv::Func::Wish, "goal"));
    h.waitIdle();

    CHECK(toolCalls >= 2); // the tool really ran on each pass
    CHECK(notices.find("**Wish stopped** (idle: two passes without real progress)") !=
          std::string::npos);

    std::error_code ec;
    fs::remove_all(dir, ec);
}

TEST_CASE("wish (sdk): a work tool that succeeds keeps the wish alive to the 50-pass ceiling") {
    // Every pass calls a host tool that succeeds: each pass resets the idle counter, so
    // the wish does not end idle -- it runs on to the pass ceiling (and the ceiling
    // still stops it).
    const fs::path dir = freshDir("work_tool");
    int toolCalls = 0;
    projv::HarnessConfig cfg;
    cfg.workspace = dir.string();
    cfg.customTools.push_back(projv::CustomTool{
        "tick", "does work", {}, [&toolCalls](const std::string&) {
            ++toolCalls;
            return std::string("ok");
        }});
    cfg.testResponder = [](const std::vector<projv::TestMessage>& msgs) {
        projv::TestReply r;
        if (lastIsTool(msgs)) {
            r.text = "done";
            return r;
        }
        r.calls.push_back({"tick", "{}"});
        return r;
    };
    projv::Harness h(cfg);
    REQUIRE(h.ok());
    std::string notices;
    h.onNotice = [&notices](const std::string& t) { notices += t + "\n"; };
    REQUIRE(h.activate(projv::Func::Wish, "goal"));
    h.waitIdle();

    CHECK(toolCalls >= 50); // one per pass, to the ceiling
    CHECK(notices.find("**Wish stopped** (passes: 50 (the ceiling))") != std::string::npos);
    CHECK(notices.find("idle:") == std::string::npos);

    std::error_code ec;
    fs::remove_all(dir, ec);
}

TEST_CASE("wish (sdk): /wish cancel queued while the wish runs stops it at the next pass") {
    // The TUI and the studio submit through the harness queue (submitAsync). A line
    // queued while the wish chain is running must break the loop at its next pass
    // boundary; without that it waited in the harness queue until the whole wish
    // ended, which read as "wish cancel does not work".
    const fs::path dir = freshDir("cancel");
    int toolCalls = 0;
    int passes = 0;
    projv::HarnessConfig cfg;
    cfg.workspace = dir.string();
    cfg.customTools.push_back(projv::CustomTool{
        "tick", "does work", {}, [&toolCalls](const std::string&) {
            ++toolCalls;
            return std::string("ok");
        }});
    projv::Harness* hp = nullptr;
    cfg.testResponder = [&passes, &hp](const std::vector<projv::TestMessage>& msgs) {
        projv::TestReply r;
        if (lastIsTool(msgs)) {
            r.text = "done";
            return r;
        }
        ++passes;
        // After a few passes the user types the cancel line, the way the studio does.
        if (passes == 3 && hp) hp->submitAsync("/wish cancel");
        r.calls.push_back({"tick", "{}"});
        return r;
    };
    projv::Harness h(cfg);
    hp = &h;
    REQUIRE(h.ok());
    std::string notices;
    h.onNotice = [&notices](const std::string& t) { notices += t + "\n"; };
    REQUIRE(h.activate(projv::Func::Wish, "goal"));
    h.waitIdle();

    CHECK(notices.find("[wish] cancelled") != std::string::npos);
    CHECK_FALSE(h.wish().active);
    CHECK(passes < 10); // stopped at the pass boundary after the cancel, not at pass 50
    CHECK(toolCalls < 50);

    std::error_code ec;
    fs::remove_all(dir, ec);
}
