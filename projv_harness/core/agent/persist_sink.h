// core/agent/persist_sink.h -- the only door an Agent has to the database.
//
// Why this exists (design "Agent factory", §5.3 / G5). An Agent used to hold a
// `Storage*` and call it directly: insertMessage, setTodoState, setWishState,
// setCompactState, plus three reads. "The runtime is the only writer" was therefore a
// convention -- true because nobody had written the other version yet -- and a
// sub-agent that was handed the session's storage could write into the session's
// database without anyone noticing.
//
// A sink is the narrow version of that door: the agent says what changed, the sink
// decides whether and where it lands. The runtime owns a Storage-backed one and can
// `rebind()` it when the session file changes; a dispatched sub-agent gets a sink that
// does nothing, which is how "a helper cannot write to the database" becomes structural
// instead of a promise.
#pragma once

#include "client/models.h"

#include <cstdint>
#include <string>
#include <vector>

namespace persist {

// Everything the agent needs back from the database, in one struct: the compaction
// cursor and summary, the TODO row, and the wish state. Deliberately a copy of the
// columns that matter to an agent -- not `Storage::State`, so this header stays free of
// the storage implementation.
struct State {
    int64_t compactUptoId = 0;
    std::string compactSummary;
    std::string compactAt;
    std::string todoPending;
    std::string todoOverview;
    std::string todoDecisions;
    std::string todoActivePrompt;
    std::string wishState;
};

class Sink {
  public:
    virtual ~Sink() = default;

    // --- writes (the agent says what changed; the sink decides where) ----------
    virtual void appendMessage(Message msg) = 0;
    virtual void commitTodo(const std::string& pending, const std::string& overview,
                            const std::string& decisions, const std::string& activePrompt) = 0;
    virtual void commitWish(const std::string& json) = 0;
    virtual void commitCompaction(int64_t cursor, const std::string& summary,
                                  const std::string& at) = 0;
    virtual void clearState() = 0;

    // --- reads (the five an agent actually needs) -----------------------------
    virtual bool isOpen() const = 0;
    virtual std::string sessionId() const = 0;
    virtual State state() const = 0;
    virtual std::vector<Message> messagesSince(int64_t cursor) = 0;
    virtual int64_t messageIdBeforeTail(int tailCount) const = 0;
};

// A sink for an agent that must not persist: a dispatched helper, a test fixture.
// Every write is dropped, every read reports "nothing there", so the agent's own logic
// still runs and the database never learns about it.
class NullSink final : public Sink {
  public:
    void appendMessage(Message) override {}
    void commitTodo(const std::string&, const std::string&, const std::string&,
                    const std::string&) override {}
    void commitWish(const std::string&) override {}
    void commitCompaction(int64_t, const std::string&, const std::string&) override {}
    void clearState() override {}
    bool isOpen() const override { return false; }
    std::string sessionId() const override { return std::string(); }
    State state() const override { return State{}; }
    std::vector<Message> messagesSince(int64_t) override { return {}; }
    int64_t messageIdBeforeTail(int) const override { return 0; }
};

} // namespace persist
