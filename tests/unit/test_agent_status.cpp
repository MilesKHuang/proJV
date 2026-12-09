// The status path is lock-free (design 01, section 4.2.2).
//
// The turn thread publishes an immutable AgentStatus snapshot with one atomic
// store; a front-end reads it with one atomic load, once per frame. Two rules are
// worth pinning without a live model:
//
//   (a) a reader never sees a half-written status -- every load is a complete
//       snapshot, so the strings it holds cannot be the ones the writer is
//       appending to;
//   (b) newTurn() and clearSession() are the second writer: they run on the
//       control thread at turn boundaries and publish an Idle snapshot, and the
//       contract is "last store wins", which is only safe because no turn is in
//       flight. A soak with real threads running both is what keeps that honest.
#include "doctest.h"

#include "client/deepseek.h"
#include "core/agent/agent.h"
#include "core/tool/registry.h"

#include <atomic>
#include <string>
#include <thread>
#include <vector>

TEST_CASE("status: a fresh agent reports Idle and is not cancelling") {
    DeepSeekClient client;
    ToolRegistry tools;
    Agent agent(client, tools);

    const AgentStatus s = agent.getStatus();
    CHECK(s.state == AgentState::Idle);
    // No publish has happened yet, so the message is the default empty one: the
    // front-ends treat "no message" and "Ready" the same, and the first publish
    // (a turn, newTurn or clearSession) sets it.
    CHECK(s.statusMessage.empty());
    CHECK(s.streamingText.empty());
    CHECK(s.reasoningText.empty());
    CHECK(s.toolProgressTotal == 0);
    CHECK_FALSE(s.cancelling);
}

TEST_CASE("status: cancel() is visible to the next read, newTurn() clears it") {
    DeepSeekClient client;
    ToolRegistry tools;
    Agent agent(client, tools);

    agent.cancel();
    CHECK(agent.getStatus().cancelling);

    // newTurn() publishes the Idle snapshot: the flag is cleared and the state a
    // reader sees is the fresh one, not the one the previous turn left behind.
    agent.newTurn();
    const AgentStatus s = agent.getStatus();
    CHECK_FALSE(s.cancelling);
    CHECK(s.state == AgentState::Idle);
}

TEST_CASE("status: the two turn-boundary writers never hand a reader a torn snapshot") {
    // The writer side is the control thread doing what a /clear or a fresh turn
    // does; the reader side is four front-ends redrawing. Every read must be a
    // complete Idle snapshot with empty buffers -- a live buffer would show its
    // strings half-emptied here.
    DeepSeekClient client;
    ToolRegistry tools;
    Agent agent(client, tools);

    // Publish the Idle snapshot once so the readers start from the state the two
    // writers below keep re-publishing: anything else they see is a torn read.
    agent.newTurn();

    std::atomic<bool> stop{false};
    std::atomic<int> reads{0};
    std::atomic<int> torn{0};
    std::vector<std::thread> readers;
    for (int i = 0; i < 4; ++i) {
        readers.emplace_back([&] {
            while (!stop.load(std::memory_order_relaxed)) {
                const AgentStatus s = agent.getStatus();
                if (s.state != AgentState::Idle || s.statusMessage != "Ready" ||
                    !s.streamingText.empty() || !s.reasoningText.empty() ||
                    s.toolProgressTotal != 0 || !s.currentToolName.empty())
                    torn.fetch_add(1, std::memory_order_relaxed);
                reads.fetch_add(1, std::memory_order_relaxed);
            }
        });
    }
    for (int i = 0; i < 300; ++i) {
        agent.newTurn();
        agent.clearSession();
    }
    stop.store(true);
    for (auto& t : readers)
        if (t.joinable()) t.join();

    CHECK(torn.load() == 0);
    CHECK(reads.load() > 0);
    // The last writer wins, and both writers publish the same Idle snapshot.
    CHECK(agent.getStatus().state == AgentState::Idle);
}

TEST_CASE("status: two agents publish independently, so there is no shared hot spot") {
    // A squad runs one Agent per role on its own thread. Every one of them owns its
    // status pointer, so one busy role can never make another role's readers wait.
    DeepSeekClient client;
    ToolRegistry tools;
    Agent a(client, tools);
    Agent b(client, tools);

    a.cancel();
    CHECK(a.getStatus().cancelling);
    CHECK_FALSE(b.getStatus().cancelling); // b knows nothing about a's turn

    b.newTurn();
    CHECK_FALSE(b.getStatus().cancelling);
    CHECK(a.getStatus().cancelling); // and a's snapshot is still a's own
}
