#pragma once
#include <string>

// One saved session, as a picker shows it.
//
// The FILE NAME is the identity (session_<timestamp>.db) and stays that way: a
// title is a label, never a rename. `title` is what the database says
// (session_meta.title); when it is empty the caller falls back to the file name,
// which is what every session written before titles existed has to show.
//
// Lives in its own header so view_model (which formats the row) and
// SessionRuntime (which produces the list) can both use it without either
// depending on the other.
struct SessionInfo {
    std::string path;        // absolute .db path -- what switchToDialog() takes
    std::string title;       // session_meta.title, may be empty
    long long updatedAt = 0; // file mtime, seconds since the epoch (0 = unknown)
};
