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
// relative paths against `workspace`. Markdown code spans, code blocks, link
// segments and http(s) URLs are skipped (the tokenizer is
// markdown_text::parseMarkdown, the same one the TUI renders). Quoted paths
// ("..." / '...') are taken whole; a bare candidate greedily matches the longest
// existing prefix, so `C:\my folder\a.txt` hits too.
// Directories are not file references. Duplicates are removed; the returned paths
// are resolved (absolute), in text order.
std::vector<std::string> findFileRefs(const std::string& text, const std::string& workspace);

// ---- dropped paths (design 06, part 2, section 4) -------------------------
//
// One dropped path, classified for the composer: an image (sniffed header, not
// the extension) or a plain file (directories included), skipped with a reason
// when missing/unreadable/over the image limits, or a silent duplicate.
enum class DropKind { Skip, Image, File };

struct DropContext {
    bool hasPill = false;              // a command pill is live: nothing may be added
    std::vector<std::string> targets;  // the attachments already in the composer
    std::vector<bool> isImage;         // parallel to targets
};

struct DropDecision {
    DropKind kind = DropKind::Skip;
    std::string target; // absolute, normalised path (empty when skipped)
    std::string label;  // the file name (empty when skipped)
    std::string error;  // why it was skipped ("" for a duplicate: silently ignored)
};

DropDecision classifyDrop(const std::string& rawPath, const DropContext& ctx);

} // namespace studio
