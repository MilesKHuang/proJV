// core/agent/compactor -- one model call, no state (design "Agent factory", §5.3.1).
//
// The plan splits compaction into "ask the model for a summary" and "decide what to do
// with it". This file is the first half, and the split is the point: a function that
// owns no session and no storage cannot quietly drop history, and the two callers that
// need a summary -- an agent compacting its OWN history (send gate, /compress) and a
// squad asking for a shareable digest of someone ELSE's -- use the same one.
//
// What stays with the caller: which messages to summarise (`Session::planCompaction`),
// applying the result (`Session::applyCompaction`), the cursor and the database row
// (`Storage::setCompactState`). Those need knowledge this file must not have.
#pragma once

#include <string>

class DeepSeekClient;

namespace compactor {

// Ask the model to summarise `input`. Returns the summary, or an empty string when the
// call failed or came back useless -- the caller must then keep the history intact and
// say so, never drop the messages it could not summarise.
//
// `systemPrompt` is the compactor's own instruction (prompts/compactor.md): a parameter
// rather than a file read, so the function has no filesystem dependency either.
std::string summarize(DeepSeekClient& client, const std::string& model,
                      const std::string& systemPrompt, const std::string& input, int maxTokens);

} // namespace compactor
