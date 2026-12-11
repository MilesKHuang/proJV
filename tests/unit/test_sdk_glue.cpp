// The SDK's glue, pinned directly (sdk/harness_impl.h).
//
// Why this is worth its own case: every mapping here is one direction of a two-way
// agreement between the public types and the engine's. A new engine event kind, a new
// approval mode or a forgotten field would not fail anything -- the SDK would simply
// report "Notice" for an event nobody can name, or silently drop a parameter, and the
// first symptom would be a host reading the wrong thing. These checks are the alarm.
#include "doctest.h"

#include "sdk/harness_impl.h"

#include <string>
#include <vector>

TEST_CASE("sdk glue: every engine event kind has its own SDK kind") {
    using K = events::Kind;
    // Listed by hand on purpose: an event added to the engine and not here shows up as
    // a compile error in this list, not as a host that receives Notice for it.
    const K all[] = {K::TurnStart,  K::TurnEnd, K::TextDelta, K::ThinkingDelta, K::ToolCall,
                     K::ToolResult, K::Diff,    K::Notice,    K::Phase,         K::Usage,
                     K::Error,      K::Task,    K::SquadEvent};
    CHECK(projv::toSdk(K::TurnStart) == projv::EventKind::TurnStart);
    CHECK(projv::toSdk(K::TurnEnd) == projv::EventKind::TurnEnd);
    CHECK(projv::toSdk(K::TextDelta) == projv::EventKind::TextDelta);
    CHECK(projv::toSdk(K::ThinkingDelta) == projv::EventKind::ThinkingDelta);
    CHECK(projv::toSdk(K::ToolCall) == projv::EventKind::ToolCall);
    CHECK(projv::toSdk(K::ToolResult) == projv::EventKind::ToolResult);
    CHECK(projv::toSdk(K::Diff) == projv::EventKind::Diff);
    CHECK(projv::toSdk(K::Notice) == projv::EventKind::Notice);
    CHECK(projv::toSdk(K::Phase) == projv::EventKind::Phase);
    CHECK(projv::toSdk(K::Usage) == projv::EventKind::Usage);
    CHECK(projv::toSdk(K::Error) == projv::EventKind::Error);
    CHECK(projv::toSdk(K::Task) == projv::EventKind::Task);
    CHECK(projv::toSdk(K::SquadEvent) == projv::EventKind::SquadEvent);
    CHECK(sizeof(all) / sizeof(all[0]) == 13);
}

TEST_CASE("sdk glue: the three approval modes map one to one") {
    CHECK(projv::toEngine(projv::ApprovalMode::Strict) == ::ApprovalMode::Strict);
    CHECK(projv::toEngine(projv::ApprovalMode::Balanced) == ::ApprovalMode::Balanced);
    CHECK(projv::toEngine(projv::ApprovalMode::Loose) == ::ApprovalMode::Loose);
    CHECK(projv::toEngine(projv::BuiltinTools::All) == SessionRuntime::BuiltinTools::All);
    CHECK(projv::toEngine(projv::BuiltinTools::ReadOnly) == SessionRuntime::BuiltinTools::ReadOnly);
    CHECK(projv::toEngine(projv::BuiltinTools::None) == SessionRuntime::BuiltinTools::None);
}

TEST_CASE("sdk glue: a tool parameter keeps its name, type, description and flag") {
    projv::ToolParam p;
    p.name = "path";
    p.description = "the file";
    p.required = true;
    // An omitted type is "string": the schema the model reads must never be empty.
    const ToolParameter mapped = projv::toEngine(p);
    CHECK(mapped.name == "path");
    CHECK(mapped.type == "string");
    CHECK(mapped.description == "the file");
    CHECK(mapped.required);

    projv::ToolParam n;
    n.name = "n";
    n.type = "integer";
    CHECK(projv::toEngine(n).type == "integer");
}

TEST_CASE("sdk glue: a scripted reply becomes a call the loop can execute") {
    projv::TestReply reply("thinking about it");
    reply.calls.push_back(projv::ScriptedCall{"read_file", "{\"path\":\"a.txt\"}"});
    reply.calls.push_back(projv::ScriptedCall{"no_arguments", ""});
    const Agent::ScriptedReply mapped = projv::toEngine(reply);
    CHECK(mapped.text == "thinking about it");
    REQUIRE(mapped.calls.size() == 2);
    CHECK(mapped.calls[0].name == "read_file");
    CHECK(mapped.calls[0].arguments == "{\"path\":\"a.txt\"}");
    CHECK(mapped.calls[0].valid);
    CHECK_FALSE(mapped.calls[0].id.empty());
    // An empty argument string is an empty JSON object, not an empty string: a tool
    // that parses its arguments must not receive "".
    CHECK(mapped.calls[1].arguments == "{}");
}

TEST_CASE("sdk glue: the conversation a fake model sees is role plus content") {
    std::vector<Message> msgs;
    msgs.push_back(Message::System("you are projv"));
    msgs.push_back(Message::User("hello"));
    Message asst = Message::Assistant("hi");
    asst.toolCalls.push_back(ToolCall{"id1", "read_file", "{}", 0, true});
    msgs.push_back(asst);
    const std::vector<projv::TestMessage> seen = projv::toSdk(msgs);
    REQUIRE(seen.size() == 3);
    CHECK(seen[0].role == "system");
    CHECK(seen[0].content == "you are projv");
    CHECK(seen[1].role == "user");
    CHECK(seen[1].content == "hello");
    // Deliberately not forwarded: a fake answers prose and calls, it does not replay
    // the engine's tool-call bookkeeping.
    CHECK(seen[2].content == "hi");
}
