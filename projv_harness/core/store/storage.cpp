#include "core/store/storage.h"
#include "common/debug_log.h"
#include "json.hpp"
#include "core/context/token_estimate.h"
#include <SQLiteCpp/Database.h>
#include <SQLiteCpp/Statement.h>
#include <SQLiteCpp/Transaction.h>
#include <SQLiteCpp/Exception.h>
#include "platform/fs_compat.h"

// -- Constructor / Destructor --------------------------------------

Storage::Storage() = default;

Storage::~Storage() {
    closeDatabase();
}

// -- Database lifecycle ---------------------------------------------

bool Storage::createDatabase(const std::string& path) {
    closeDatabase();
    try {
        // Step 1: Open writeDb_ with create flag, enable WAL, create tables
        writeDb_ =
            std::make_unique<SQLite::Database>(path, SQLite::OPEN_READWRITE | SQLite::OPEN_CREATE,
                                               3000 // busy timeout 3s
            );
        currentPath_ = path;

        // Enable WAL mode + foreign keys (concurrent read performance)
        writeDb_->exec("PRAGMA journal_mode = WAL;");
        writeDb_->exec("PRAGMA foreign_keys = ON;");

        if (!ensureTables()) {
            debugLogErr("[Storage] createDatabase: ensureTables failed");
            writeDb_.reset();
            currentPath_.clear();
            return false;
        }

        // Step 2: Open read-only connection (WAL allows concurrent reads)
        if (!openReadDb()) {
            debugLogErr("[Storage] createDatabase: openReadDb failed");
            writeDb_.reset();
            currentPath_.clear();
            return false;
        }

        debugLogf("[Storage] Created database (dual): %s", path.c_str());
        return true;
    } catch (const SQLite::Exception& e) {
        debugLogf("[Storage] createDatabase exception: %s", e.what());
        writeDb_.reset();
        readDb_.reset();
        currentPath_.clear();
        return false;
    }
}

bool Storage::openDatabase(const std::string& path) {
    closeDatabase();
    try {
        // Open write connection
        writeDb_ = std::make_unique<SQLite::Database>(path, SQLite::OPEN_READWRITE, 3000);
        currentPath_ = path;

        // Enable WAL mode for existing databases
        writeDb_->exec("PRAGMA journal_mode = WAL;");
        writeDb_->exec("PRAGMA foreign_keys = ON;");

        // Ensure the schema is complete (tolerate older versions missing columns such as
        // reasoning_content).
        if (!ensureTables()) {
            debugLogErr("[Storage] openDatabase: ensureTables failed");
            writeDb_.reset();
            currentPath_.clear();
            return false;
        }

        // Open read-only connection
        if (!openReadDb()) {
            debugLogErr("[Storage] openDatabase: openReadDb failed");
            writeDb_.reset();
            currentPath_.clear();
            return false;
        }

        debugLogf("[Storage] Opened database (dual): %s", path.c_str());
        return true;
    } catch (const SQLite::Exception& e) {
        debugLogf("[Storage] openDatabase exception: %s", e.what());
        writeDb_.reset();
        readDb_.reset();
        currentPath_.clear();
        return false;
    }
}

bool Storage::openReadDb() {
    try {
        readDb_ = std::make_unique<SQLite::Database>(currentPath_, SQLite::OPEN_READONLY, 500);
        return true;
    } catch (const SQLite::Exception& e) {
        debugLogf("[Storage] openReadDb exception: %s", e.what());
        return false;
    }
}

void Storage::closeDatabase() {
    // Close read connection first so the writer can checkpoint the WAL.
    if (readDb_) {
        debugLogf("[Storage] Closed read connection: %s", currentPath_.c_str());
    }
    readDb_.reset();

    if (writeDb_) {
        // Merge the WAL back into the main DB before closing.
        try {
            writeDb_->exec("PRAGMA wal_checkpoint(TRUNCATE);");
        } catch (...) {
        }
        debugLogf("[Storage] Closed write connection: %s", currentPath_.c_str());
    }
    writeDb_.reset();
    currentPath_.clear();
}

std::string Storage::sessionId() const {
    if (currentPath_.empty()) return std::string();
    const fs::path p(currentPath_);
    return p.stem().string();
}
// -- Schema ---------------------------------------------------------
bool Storage::ensureTables() {
    // No handle = a close() ran (or an open failed) before the DDL did. Returning
    // false makes the caller's error path take over; dereferencing writeDb_ here
    // was a whole-process SIGSEGV (2026-12-20, daily::Driver::poll -> openDatabase).
    if (!writeDb_) return false;
    try {
        writeDb_->exec(R"(
            CREATE TABLE IF NOT EXISTS messages (
                id                INTEGER PRIMARY KEY AUTOINCREMENT,
                role              TEXT NOT NULL,
                content           TEXT,
                reasoning_content TEXT DEFAULT '',
                tool_call_id      TEXT DEFAULT '',
                name              TEXT DEFAULT '',
                token_count       INTEGER DEFAULT 0,
                image_paths       TEXT DEFAULT '',
                synthetic         INTEGER DEFAULT 0,
                diff              TEXT DEFAULT '',
                duration_ms       INTEGER DEFAULT 0,
                squad_run_id      TEXT DEFAULT '',
                created_at        TEXT NOT NULL DEFAULT (datetime('now'))
            );
        )");
        // Migration: add reasoning_content column to existing databases
        try {
            writeDb_->exec("ALTER TABLE messages ADD COLUMN reasoning_content TEXT DEFAULT ''");
        } catch (const SQLite::Exception&) {
            // Column already exists -- safe to ignore
        }
        // Migration: image_paths (vision attachments, JSON array of paths).
        try {
            writeDb_->exec("ALTER TABLE messages ADD COLUMN image_paths TEXT DEFAULT ''");
        } catch (const SQLite::Exception&) {
            // Column already exists -- safe to ignore
        }
        // Migration: synthetic (1 = the framework injected this message, not the
        // user; e.g. the image round requested by the view_image tool).
        try {
            writeDb_->exec("ALTER TABLE messages ADD COLUMN synthetic INTEGER DEFAULT 0");
        } catch (const SQLite::Exception&) {
            // Column already exists -- safe to ignore
        }
        // Migration: diff (unified diff a file-writing tool produced, shown in
        // its own TUI bubble on replay). Display only -- never sent to the API.
        try {
            writeDb_->exec("ALTER TABLE messages ADD COLUMN diff TEXT DEFAULT ''");
        } catch (const SQLite::Exception&) {
            // Column already exists -- safe to ignore
        }
        // Migration: duration_ms (wall time of the tool call, shown on the tool
        // row). Display only -- never sent to the API.
        try {
            writeDb_->exec("ALTER TABLE messages ADD COLUMN duration_ms INTEGER DEFAULT 0");
        } catch (const SQLite::Exception&) {
            // Column already exists -- safe to ignore
        }
        // Migration: squad_run_id (which squad run wrote this role message, so a
        // replayed session folds the same way the live one did). Display only.
        // It was created as `skill_run_id` -- a name that said skill for a value
        // that was always a squad run id. A database from before the rename keeps
        // its old column AND gets the values copied, so a replay still folds.
        try {
            writeDb_->exec("ALTER TABLE messages ADD COLUMN squad_run_id TEXT DEFAULT ''");
        } catch (const SQLite::Exception&) {
            // Column already exists -- safe to ignore
        }
        try {
            writeDb_->exec("UPDATE messages SET squad_run_id = skill_run_id "
                           "WHERE squad_run_id = '' AND skill_run_id != ''");
        } catch (const SQLite::Exception&) {
            // No old column in this database: nothing to carry over.
        }
        writeDb_->exec(R"(
            CREATE TABLE IF NOT EXISTS tool_calls (
                id           INTEGER PRIMARY KEY AUTOINCREMENT,
                message_id   INTEGER NOT NULL,
                call_index   INTEGER DEFAULT 0,
                tool_call_id TEXT NOT NULL,
                name         TEXT NOT NULL,
                arguments    TEXT,
                FOREIGN KEY (message_id) REFERENCES messages(id) ON DELETE CASCADE
            );
        )");
        // Session metadata: one row, id = 1. A table of its own rather than a
        // column on every message, because a title belongs to the FILE, and the
        // messages table is append-only history.
        writeDb_->exec(R"(
            CREATE TABLE IF NOT EXISTS session_meta (
                id    INTEGER PRIMARY KEY CHECK (id = 1),
                title TEXT DEFAULT '',
                compact_upto_id    INTEGER DEFAULT 0,
                compact_summary    TEXT DEFAULT '',
                compact_at         TEXT DEFAULT '',
                todo_pending       TEXT DEFAULT '',
                todo_overview      TEXT DEFAULT '',
                todo_decisions     TEXT DEFAULT '',
                todo_active_prompt TEXT DEFAULT '',
                wish_state         TEXT DEFAULT '',
                used_skills        TEXT DEFAULT ''
            );
        )");
        // Migration: the session state columns (design 02). A database written before
        // them reads as "never compacted", which is exactly what it is.
        for (const char* ddl :
             {"ALTER TABLE session_meta ADD COLUMN compact_upto_id INTEGER DEFAULT 0",
              "ALTER TABLE session_meta ADD COLUMN compact_summary TEXT DEFAULT ''",
              "ALTER TABLE session_meta ADD COLUMN compact_at TEXT DEFAULT ''",
              "ALTER TABLE session_meta ADD COLUMN todo_pending TEXT DEFAULT ''",
              "ALTER TABLE session_meta ADD COLUMN todo_overview TEXT DEFAULT ''",
              "ALTER TABLE session_meta ADD COLUMN todo_decisions TEXT DEFAULT ''",
              "ALTER TABLE session_meta ADD COLUMN todo_active_prompt TEXT DEFAULT ''",
              "ALTER TABLE session_meta ADD COLUMN wish_state TEXT DEFAULT ''",
              "ALTER TABLE session_meta ADD COLUMN used_skills TEXT DEFAULT ''"}) {
            try {
                writeDb_->exec(ddl);
            } catch (const SQLite::Exception&) {
                // Column already exists -- safe to ignore
            }
        }
        return true;
    } catch (const SQLite::Exception& e) {
        debugLogf("[Storage] ensureTables exception: %s", e.what());
        return false;
    }
}

// -- Session metadata -------------------------------------------------

bool Storage::setTitle(const std::string& title) {
    if (!writeDb_) return false;
    try {
        // A database written before titles existed has no table yet; creating it
        // here keeps setTitle() usable on an old session that is being continued.
        writeDb_->exec("CREATE TABLE IF NOT EXISTS session_meta ("
                       "id INTEGER PRIMARY KEY CHECK (id = 1), title TEXT DEFAULT '')");
        SQLite::Statement st(*writeDb_, "INSERT INTO session_meta (id, title) VALUES (1, ?) "
                                        "ON CONFLICT(id) DO UPDATE SET title = excluded.title");
        st.bind(1, title);
        st.exec();
        return true;
    } catch (const SQLite::Exception& e) {
        debugLogWarnf("[Storage] setTitle failed: %s", e.what());
        return false;
    }
}

namespace {

// One place that creates the state row and every column it needs, so an old session
// gains them the first time it is written (the same rule setTitle() has always had).
void ensureSessionMeta(SQLite::Database& db) {
    db.exec("CREATE TABLE IF NOT EXISTS session_meta ("
            "id INTEGER PRIMARY KEY CHECK (id = 1), title TEXT DEFAULT '', "
            "compact_upto_id INTEGER DEFAULT 0, compact_summary TEXT DEFAULT '', "
            "compact_at TEXT DEFAULT '', todo_pending TEXT DEFAULT '', "
            "todo_overview TEXT DEFAULT '', todo_decisions TEXT DEFAULT '', "
            "todo_active_prompt TEXT DEFAULT '', wish_state TEXT DEFAULT '', "
            "used_skills TEXT DEFAULT '')");
}

} // namespace

Storage::State Storage::state() const {
    State s;
    if (!readDb_) return s;
    try {
        SQLite::Statement hasTable(*readDb_,
                                   "SELECT name FROM sqlite_master WHERE type = 'table' AND name = "
                                   "'session_meta'");
        if (!hasTable.executeStep()) return s; // written before titles existed
        SQLite::Statement st(*readDb_,
                             "SELECT COALESCE(compact_upto_id, 0), COALESCE(compact_summary, ''), "
                             "COALESCE(compact_at, ''), COALESCE(todo_pending, ''), "
                             "COALESCE(todo_overview, ''), COALESCE(todo_decisions, ''), "
                             "COALESCE(todo_active_prompt, ''), COALESCE(wish_state, ''), "
                             "COALESCE(used_skills, '') FROM session_meta WHERE id = 1");
        if (!st.executeStep()) return s;
        s.compactUptoId = st.getColumn(0).getInt64();
        s.compactSummary = st.getColumn(1).getString();
        s.compactAt = st.getColumn(2).getString();
        s.todoPending = st.getColumn(3).getString();
        s.todoOverview = st.getColumn(4).getString();
        s.todoDecisions = st.getColumn(5).getString();
        s.todoActivePrompt = st.getColumn(6).getString();
        s.wishState = st.getColumn(7).getString();
        s.usedSkills = st.getColumn(8).getString();
    } catch (const SQLite::Exception& e) {
        // A database from before the state columns: the defaults ARE the truth there.
        debugLogWarnf("[Storage] state() failed: %s", e.what());
    }
    return s;
}

bool Storage::setCompactState(int64_t uptoId, std::string summary, std::string at) {
    if (!writeDb_) return false;
    try {
        ensureSessionMeta(*writeDb_);
        SQLite::Statement st(
            *writeDb_,
            "INSERT INTO session_meta (id, compact_upto_id, compact_summary, compact_at) "
            "VALUES (1, ?, ?, ?) ON CONFLICT(id) DO UPDATE SET "
            "compact_upto_id = excluded.compact_upto_id, "
            "compact_summary = excluded.compact_summary, compact_at = excluded.compact_at");
        st.bind(1, uptoId);
        st.bind(2, summary);
        st.bind(3, at);
        st.exec();
        return true;
    } catch (const SQLite::Exception& e) {
        debugLogWarnf("[Storage] setCompactState failed: %s", e.what());
        return false;
    }
}

int64_t Storage::messageIdBeforeTail(int tailCount) const {
    if (!readDb_) return 0;
    if (tailCount < 0) tailCount = 0;
    try {
        const int64_t total = readDb_->execAndGet("SELECT count(*) FROM messages").getInt64();
        const int64_t at = total - tailCount - 1; // 0-based index of that row
        if (at < 0) return 0;
        SQLite::Statement st(*readDb_, "SELECT id FROM messages ORDER BY id ASC LIMIT 1 OFFSET ?");
        st.bind(1, at);
        if (!st.executeStep()) return 0;
        return st.getColumn(0).getInt64();
    } catch (const SQLite::Exception& e) {
        debugLogWarnf("[Storage] messageIdBeforeTail failed: %s", e.what());
        return 0;
    }
}

bool Storage::setTodoState(std::string pending, std::string overview, std::string decisions,
                           std::string activePrompt) {
    if (!writeDb_) return false;
    try {
        ensureSessionMeta(*writeDb_);
        SQLite::Statement st(
            *writeDb_,
            "INSERT INTO session_meta (id, todo_pending, todo_overview, todo_decisions, "
            "todo_active_prompt) VALUES (1, ?, ?, ?, ?) ON CONFLICT(id) DO UPDATE SET "
            "todo_pending = excluded.todo_pending, todo_overview = excluded.todo_overview, "
            "todo_decisions = excluded.todo_decisions, "
            "todo_active_prompt = excluded.todo_active_prompt");
        st.bind(1, pending);
        st.bind(2, overview);
        st.bind(3, decisions);
        st.bind(4, activePrompt);
        st.exec();
        return true;
    } catch (const SQLite::Exception& e) {
        debugLogWarnf("[Storage] setTodoState failed: %s", e.what());
        return false;
    }
}

bool Storage::setWishState(std::string json) {
    if (!writeDb_) return false;
    try {
        ensureSessionMeta(*writeDb_);
        SQLite::Statement st(*writeDb_,
                             "INSERT INTO session_meta (id, wish_state) VALUES (1, ?) "
                             "ON CONFLICT(id) DO UPDATE SET wish_state = excluded.wish_state");
        st.bind(1, json);
        st.exec();
        return true;
    } catch (const SQLite::Exception& e) {
        debugLogWarnf("[Storage] setWishState failed: %s", e.what());
        return false;
    }
}

bool Storage::setUsedSkills(std::string json) {
    if (!writeDb_) return false;
    try {
        ensureSessionMeta(*writeDb_);
        SQLite::Statement st(*writeDb_,
                             "INSERT INTO session_meta (id, used_skills) VALUES (1, ?) "
                             "ON CONFLICT(id) DO UPDATE SET used_skills = excluded.used_skills");
        st.bind(1, json);
        st.exec();
        return true;
    } catch (const SQLite::Exception& e) {
        debugLogWarnf("[Storage] setUsedSkills failed: %s", e.what());
        return false;
    }
}

bool Storage::clearState() {
    // The title stays: it names the file, not the conversation that just ended.
    return setCompactState(0, std::string(), std::string()) &&
           setTodoState(std::string(), std::string(), std::string(), std::string()) &&
           setWishState(std::string()) && setUsedSkills(std::string());
}

std::string Storage::title() const {
    if (!readDb_) return std::string();
    try {
        SQLite::Statement hasTable(*readDb_,
                                   "SELECT name FROM sqlite_master WHERE type = 'table' AND name = "
                                   "'session_meta'");
        if (!hasTable.executeStep()) return std::string(); // pre-title database
        SQLite::Statement st(*readDb_, "SELECT title FROM session_meta WHERE id = 1");
        if (!st.executeStep()) return std::string();
        const SQLite::Column col = st.getColumn(0);
        if (col.isNull()) return std::string();
        return col.getString();
    } catch (const SQLite::Exception& e) {
        debugLogWarnf("[Storage] title() failed: %s", e.what());
        return std::string();
    }
}

std::string readSessionTitle(const std::string& dbPath) {
    try {
        // Read-only: the picker must never create, migrate or lock the file it
        // is only showing.
        SQLite::Database db(dbPath, SQLite::OPEN_READONLY);
        SQLite::Statement hasTable(
            db, "SELECT name FROM sqlite_master WHERE type = 'table' AND name = 'session_meta'");
        if (!hasTable.executeStep()) return std::string();
        SQLite::Statement st(db, "SELECT title FROM session_meta WHERE id = 1");
        if (!st.executeStep()) return std::string();
        const SQLite::Column col = st.getColumn(0);
        if (col.isNull()) return std::string();
        return col.getString();
    } catch (const std::exception& e) {
        debugLogWarnf("[Storage] cannot read the title of %s: %s", dbPath.c_str(), e.what());
        return std::string();
    }
}

// -- Vision attachments: paths only, as a JSON array -----------------
static std::string imagePathsToJson(const std::vector<ImageAttachment>& images) {
    if (images.empty()) return std::string();
    nlohmann::json arr = nlohmann::json::array();
    for (const auto& img : images)
        arr.push_back(img.path);
    return arr.dump();
}

static std::vector<ImageAttachment> imagePathsFromJson(const std::string& json) {
    std::vector<ImageAttachment> out;
    if (json.empty()) return out;
    try {
        auto j = nlohmann::json::parse(json);
        if (!j.is_array()) return out;
        for (const auto& v : j) {
            if (!v.is_string()) continue;
            ImageAttachment img;
            img.path = v.get<std::string>();
            img.detail = "auto";
            out.push_back(std::move(img));
        }
    } catch (...) {
        // Corrupt column: treat as "no images" instead of failing the row.
    }
    return out;
}

// token_count has no reader anywhere in the tree; it exists for future analysis
// of stored sessions. The estimate is shared with Session (token_estimate.h) so
// both stay on the same calibration.
int64_t Storage::insertMessage(const Message& msg) {
    if (!writeDb_) return -1;
    try {
        SQLite::Transaction transaction(*writeDb_, SQLite::TransactionBehavior::IMMEDIATE);

        size_t tokens = estimateTokensForText(msg.content);

        SQLite::Statement stmt(*writeDb_, "INSERT INTO messages (role, content, reasoning_content, "
                                          "tool_call_id, name, token_count, image_paths, "
                                          "synthetic, diff, duration_ms, squad_run_id) "
                                          "VALUES (?, ?, ?, ?, ?, ?, ?, ?, ?, ?, ?)");
        stmt.bind(1, msg.role);
        stmt.bind(2, msg.content);
        stmt.bind(3, msg.reasoningContent);
        stmt.bind(4, msg.toolCallId);
        stmt.bind(5, msg.name);
        stmt.bind(6, static_cast<int64_t>(tokens));
        stmt.bind(7, imagePathsToJson(msg.images));
        stmt.bind(8, msg.synthetic ? 1 : 0);
        stmt.bind(9, msg.diff);
        stmt.bind(10, msg.durationMs);
        stmt.bind(11, msg.squadRunId);
        stmt.exec();

        int64_t messageId = writeDb_->execAndGet("SELECT last_insert_rowid()").getInt64();

        // Insert tool_calls for assistant messages
        if (!msg.toolCalls.empty()) {
            if (!insertToolCalls(messageId, msg.toolCalls)) {
                debugLogErr("[Storage] insertMessage: insertToolCalls failed");
            }
        }

        transaction.commit();

        debugLogf("[Storage] insertMessage: id=%lld role=%s (%zu chars)", (long long)messageId,
                  msg.role.c_str(), msg.content.size());
        return messageId;
    } catch (const SQLite::Exception& e) {
        debugLogf("[Storage] insertMessage exception: %s", e.what());
        return -1;
    }
}

std::vector<Message> Storage::queryMessages(int64_t sinceId) {
    std::vector<Message> result;
    if (!readDb_) return result;
    try {
        SQLite::Statement stmt(*readDb_,
                               "SELECT id, role, content, reasoning_content, tool_call_id, name, "
                               "COALESCE(image_paths, ''), COALESCE(synthetic, 0), "
                               "COALESCE(diff, ''), COALESCE(duration_ms, 0), "
                               "COALESCE(squad_run_id, '') "
                               "FROM messages WHERE id > ? ORDER BY id");
        stmt.bind(1, sinceId);

        while (stmt.executeStep()) {
            Message msg;
            int64_t msgId = stmt.getColumn(0).getInt64();
            msg.id = msgId;
            msg.role = stmt.getColumn(1).getString();
            msg.content = stmt.getColumn(2).getString();
            msg.reasoningContent = stmt.getColumn(3).getString();
            msg.toolCallId = stmt.getColumn(4).getString();
            msg.name = stmt.getColumn(5).getString();
            msg.images = imagePathsFromJson(stmt.getColumn(6).getString());
            msg.synthetic = stmt.getColumn(7).getInt() != 0;
            msg.diff = stmt.getColumn(8).getString();
            msg.durationMs = stmt.getColumn(9).getInt64();
            msg.squadRunId = stmt.getColumn(10).getString();

            // Load tool calls for assistant messages
            if (msg.role == "assistant") {
                msg.toolCalls = queryToolCalls(msgId);
            }

            result.push_back(std::move(msg));
        }
    } catch (const SQLite::Exception& e) {
        debugLogf("[Storage] queryMessages exception (SQLite): %s", e.what());
    } catch (const std::exception& e) {
        debugLogf("[Storage] queryMessages exception (std): %s", e.what());
    }
    return result;
}

// -- Tool calls operations -----------------------------------------

bool Storage::insertToolCalls(int64_t messageId, const std::vector<ToolCall>& calls) {
    if (!writeDb_) return false;
    try {
        for (size_t i = 0; i < calls.size(); ++i) {
            SQLite::Statement stmt(
                *writeDb_,
                "INSERT INTO tool_calls (message_id, call_index, tool_call_id, name, arguments) "
                "VALUES (?, ?, ?, ?, ?)");
            stmt.bind(1, messageId);
            stmt.bind(2, static_cast<int64_t>(i));
            stmt.bind(3, calls[i].id);
            stmt.bind(4, calls[i].name);
            stmt.bind(5, calls[i].arguments);
            stmt.exec();
        }
        return true;
    } catch (const SQLite::Exception& e) {
        debugLogf("[Storage] insertToolCalls exception: %s", e.what());
        return false;
    }
}

std::vector<ToolCall> Storage::queryToolCalls(int64_t messageId) {
    std::vector<ToolCall> result;
    if (!readDb_) return result;
    try {
        SQLite::Statement stmt(*readDb_,
                               "SELECT tool_call_id, name, arguments, call_index "
                               "FROM tool_calls WHERE message_id = ? ORDER BY call_index");
        stmt.bind(1, messageId);

        while (stmt.executeStep()) {
            ToolCall tc;
            tc.id = stmt.getColumn(0).getString();
            tc.name = stmt.getColumn(1).getString();
            tc.arguments = stmt.getColumn(2).getString();
            tc.index = stmt.getColumn(3).getInt();
            result.push_back(std::move(tc));
        }
    } catch (const SQLite::Exception& e) {
        debugLogf("[Storage] queryToolCalls exception (SQLite): %s", e.what());
    } catch (const std::exception& e) {
        debugLogf("[Storage] queryToolCalls exception (std): %s", e.what());
    }
    return result;
}
