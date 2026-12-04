#pragma once
#include <string>
#include <vector>
#include <memory>
#include "client/models.h"

namespace SQLite {
class Database;
}

// --- SQLite storage layer ------------------------------------------
// Dual-connection design: readDb_ (OPEN_READONLY) and writeDb_ (OPEN_READWRITE).
// Read methods always use readDb_; write methods always use writeDb_.
// With WAL mode, SQLite supports concurrent reads from one reader and one writer
// without locks. Writes are synchronous on the Agent thread (no separate write queue).
//
// Thread safety:
//   - Read: safe from any thread (WAL multi-reader)
//   - Write: called synchronously on the Agent thread (single writer, no queue needed)
class Storage {
  public:
    Storage();
    ~Storage();

    // Non-copyable
    Storage(const Storage&) = delete;
    Storage& operator=(const Storage&) = delete;

    // -- Database lifecycle --------------------------------------
    // Create a new .db file -- opens writeDb_ (OPEN_READWRITE | OPEN_CREATE),
    // creates tables, then opens readDb_ (OPEN_READONLY).
    bool createDatabase(const std::string& path);

    // Open an existing .db file -- opens both connections.
    bool openDatabase(const std::string& path);

    // Close both connections.
    void closeDatabase();

    bool isOpen() const { return readDb_ != nullptr && writeDb_ != nullptr; }
    const std::string& currentPath() const { return currentPath_; }

    // Session identity for the snapshot index: the database file name without
    // its extension ("session_2026-11-12_22-15-03"). Empty before the database
    // exists -- the caller substitutes a per-process fallback.
    std::string sessionId() const;

    // -- Session metadata (its own table, one row) ----------------------
    // The conversation title lives in session_meta, NOT in the messages table and
    // NOT in the file name: a title is a label, the file keeps its timestamp name.
    // setTitle() also makes sure the table exists, so a database written before
    // titles existed gains one the first time it is saved.
    bool setTitle(const std::string& title);
    // "" when the table or the row is missing -- callers fall back to the file name.
    std::string title() const;

    // -- Message operations (core data) --------------------------
    // Insert a message and return its row id, or -1 on failure.
    // If the message has toolCalls, they are automatically written
    // to the tool_calls table.
    int64_t insertMessage(const Message& msg);

    // Query messages with id > sinceId (0 = all), ordered by id.
    std::vector<Message> queryMessages(int64_t sinceId = 0);

  private:
    std::unique_ptr<SQLite::Database> readDb_;  // OPEN_READONLY -- any thread
    std::unique_ptr<SQLite::Database> writeDb_; // OPEN_READWRITE -- writer thread only
    std::string currentPath_;

    // Create all required tables (idempotent) -- uses writeDb_
    bool ensureTables();

    // Write tool_calls rows for a message; returns false on failure
    bool insertToolCalls(int64_t messageId, const std::vector<ToolCall>& calls);

    // Read tool_calls rows for a message
    std::vector<ToolCall> queryToolCalls(int64_t messageId);

    // Helper: open the read-only connection from currentPath_
    bool openReadDb();
};

// Read only the title of a session file, without opening its write side and
// without needing a Storage object: the session picker walks every .db in
// projv_files/sessions, and a picker must never create or migrate a file it is
// only showing. "" when the file has no session_meta table (written before
// titles existed) or the row is empty.
std::string readSessionTitle(const std::string& dbPath);

// How many message rows a session file holds, read-only and without opening its
// write side. -1 when the file is missing or unreadable. The daily pane uses it to
// decide that a day's transcript has run away: loading a thousand messages on the
// UI thread is what made the window sit there saying "not responding".
int readSessionMessageCount(const std::string& dbPath);
