// tests/unit/test_compaction_cursor.cpp
//
// applyCompaction() must hand back the compaction cursor: the largest message id it
// summarized (session.h, applyCompaction). The function used to compute that value
// and then fall off its end without a return statement -- undefined behaviour that
// the arm64 Android build turned into a SIGSEGV inside applyCompaction the first
// time a long conversation was compacted.
#include "doctest.h"

#include "core/context/session.h"

#include <string>
#include <vector>

TEST_CASE("applyCompaction returns the cursor: the largest id it summarized") {
    Session s;
    std::vector<Message> msgs;
    msgs.push_back(Message::System("system prompt"));
    for (int i = 0; i < 6; ++i) {
        Message m = Message::User("message " + std::to_string(i));
        m.id = 10 + i;
        msgs.push_back(m);
    }
    s.loadMessages(std::move(msgs));

    Session::CompactionPlan plan;
    plan.pinnedIndices = {0};
    plan.summarizeIndices = {1, 2, 3}; // ids 10, 11, 12
    const int64_t cursor = s.applyCompaction(plan, "summary text");
    CHECK(cursor == 12);
    // system + summary + the three messages that were kept
    CHECK(s.messageCount() == 5);
}

TEST_CASE("applyCompaction returns 0 when it does nothing") {
    Session s;
    std::vector<Message> msgs;
    msgs.push_back(Message::System("system prompt"));
    s.loadMessages(std::move(msgs));
    Session::CompactionPlan empty;
    CHECK(s.applyCompaction(empty, "summary") == 0);
    CHECK(s.applyCompaction(empty, "") == 0);
}
