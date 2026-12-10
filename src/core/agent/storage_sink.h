// core/agent/storage_sink.h -- the one Sink implementation: a Storage pointer, rebindable.
//
// The runtime owns one of these (`SessionRuntime::sink_`) and calls `rebind(&storage_)`
// whenever the session file changes -- switching panes, reiniting, opening a dialog. A
// sink that held the Storage by value, or cached the pointer at construction, would keep
// writing into the database of the session the user just left (the plan's R20).
#pragma once

#include "core/agent/persist_sink.h"

class Storage;

namespace persist {

class StorageSink final : public Sink {
  public:
    StorageSink() = default;
    explicit StorageSink(Storage* storage) : storage_(storage) {}

    // Point at another database. Null means "nothing is open": every write is dropped
    // and every read reports nothing, which is what a session before initialize() is.
    void rebind(Storage* storage) { storage_ = storage; }
    Storage* target() const { return storage_; }

    void appendMessage(Message msg) override;
    void commitTodo(const std::string& pending, const std::string& overview,
                    const std::string& decisions, const std::string& activePrompt) override;
    void commitWish(const std::string& json) override;
    void commitCompaction(int64_t cursor, const std::string& summary,
                          const std::string& at) override;
    void clearState() override;

    bool isOpen() const override;
    std::string sessionId() const override;
    State state() const override;
    std::vector<Message> messagesSince(int64_t cursor) override;
    int64_t messageIdBeforeTail(int tailCount) const override;

  private:
    Storage* storage_ = nullptr;
};

} // namespace persist
