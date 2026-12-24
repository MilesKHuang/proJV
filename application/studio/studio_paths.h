// proJV studio -- the file paths a chat bubble's text mentions (design 06, part 2.1).
//
// Pure string work + filesystem existence checks, no ImGui: the bubble draws a row
// of reference capsules under its text from findFileRefs(), and the unit tests pin
// the recognition rules without a window.
#pragma once

#include <string>
#include <vector>

namespace studio {

// The file paths a bubble text mentions: absolute (C:\..., C:/..., /..., \\server...)
// and relative (./..., ../...) tokens that resolve to an existing regular file --
// relative paths against `workspace`. Markdown code spans, code blocks and link
// segments are skipped (the tokenizer is markdown_text::parseMarkdown, the same one
// the TUI renders). Quoted paths ("..." / '...') are taken whole; a bare candidate
// greedily matches the longest existing prefix, so `C:\my folder\a.txt` hits too.
// Directories are not file references. Duplicates are removed; the returned paths
// are resolved (absolute), in text order.
std::vector<std::string> findFileRefs(const std::string& text, const std::string& workspace);

} // namespace studio
