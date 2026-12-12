// core/agent/storage_sink.cpp -- see the header.
#include "core/agent/storage_sink.h"

#include "core/store/storage.h"

namespace persist {

namespace {
bool open(const Storage* s) {
    return s != nullptr && s->isOpen();
}
} // namespace

void StorageSink::appendMessage(Message msg) {
    if (open(storage_)) storage_->insertMessage(msg);
}

void StorageSink::commitTodo(const std::string& pending, const std::string& overview,
                             const std::string& decisions, const std::string& activePrompt) {
    if (open(storage_)) storage_->setTodoState(pending, overview, decisions, activePrompt);
}

void StorageSink::commitWish(const std::string& json) {
    if (open(storage_)) storage_->setWishState(json);
}

void StorageSink::commitCompaction(int64_t cursor, const std::string& summary,
                                   const std::string& at) {
    if (open(storage_)) storage_->setCompactState(cursor, summary, at);
}

void StorageSink::clearState() {
    if (open(storage_)) storage_->clearState();
}

bool StorageSink::isOpen() const {
    return open(storage_);
}

std::string StorageSink::sessionId() const {
    return open(storage_) ? storage_->sessionId() : std::string();
}

State StorageSink::state() const {
    State out;
    if (!open(storage_)) return out;
    const Storage::State st = storage_->state();
    out.compactUptoId = st.compactUptoId;
    out.compactSummary = st.compactSummary;
    out.compactAt = st.compactAt;
    out.todoPending = st.todoPending;
    out.todoOverview = st.todoOverview;
    out.todoDecisions = st.todoDecisions;
    out.todoActivePrompt = st.todoActivePrompt;
    out.wishState = st.wishState;
    return out;
}

std::vector<Message> StorageSink::messagesSince(int64_t cursor) {
    if (!open(storage_)) return {};
    return storage_->queryMessages(cursor);
}

int64_t StorageSink::messageIdBeforeTail(int tailCount) const {
    return open(storage_) ? storage_->messageIdBeforeTail(tailCount) : 0;
}

} // namespace persist
