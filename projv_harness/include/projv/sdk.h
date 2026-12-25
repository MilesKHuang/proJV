// projv/sdk.h -- the stable surface for embedding proJV's engine in another
// program (design "SDK / HarnessCore", 01_SDK_FRAMEWORK).
//
// What this header is: the whole engine -- agent factory, one turn loop, events,
// cancellation, persistence, tools, resource assembly -- reachable without a
// terminal, a window, or a single internal header. proJV's own TUI and studio run on
// the same engine; they are an assembly of it, not a second implementation.
//
// What this header is not: a plugin system. Everything registerable is a file
// (skills, squads, prompts, themes, pytool, mcp.json); `customTools` here is a HOST
// capability, i.e. the embedding program lending its own functions to the model. The
// sandbox for those is the host's business, and proJV loads no code from disk.
//
// Rules this header keeps, because a caller cannot check them:
//   * it includes nothing from src/: an embedder compiles against this file only;
//   * every type is a value or a pointer-to-impl, so the ABI stays this file's
//     problem and not the caller's (there is NO ABI stability promise -- v1 is
//     source integration, see the design's E7);
//   * callbacks fire on the thread that runs the turn, which for ask() is the
//     caller's thread and for submitAsync() is the harness's own worker. They must
//     not block for long and must not touch a UI directly: post, then return.
#pragma once

#include <cstddef>
#include <functional>
#include <memory>
#include <string>
#include <utility>
#include <vector>

// The platform's process runner (platform/process/iprocess_runner.h). Declared at
// global scope because that is where the engine's type lives: a pointer to a
// projv-namespaced one would be a different, empty type.
class IProcessRunner;

namespace projv {

// --- configuration -------------------------------------------------------

// How strictly a destructive shell command has to be approved. This is "how much
// does it ask" (the engine's ApprovalMode); "who answers" is onApproval below, and
// the two are deliberately separate dials (design 3.7).
enum class ApprovalMode { Strict, Balanced, Loose };

// Which built-in tools this harness carries (design 6.3):
//   All      -- everything: files, shell, web, python, squads, images, fan-out;
//   NoShell  -- everything that works in-process (files, search, edit, memory,
//               web, fan-out, squads, images) but nothing that needs a child
//               process: no exec_shell, no task_output, no format_file, no
//               pytool. This is the dial for a platform with no shell at all
//               (Android) and for a host that wants a file+web agent;
//   ReadOnly -- read_file/list_dir/file_search/grep_files + web reads + the
//               read-only fan-out, and nothing that writes or runs;
//   None     -- no built-in tool at all. customTools still register.
enum class BuiltinTools { All, NoShell, ReadOnly, None };

// Host rules the roots cannot express. Unset members mean "the platform has no
// opinion" -- the desktop behaviour, byte for byte.
struct PlatformHooks {
    // Asked before a write that already passed the root check. false refuses the
    // write with the usual __WORKSPACE_VIOLATION__ reply. On Android this is the
    // scoped-storage question ("may this app write there at all?").
    //
    // Installed on the turn thread when a turn starts and cleared when it ends
    // (the same lifetime as the batch write scope).
    std::function<bool(const std::string&)> canWrite;

    // One read-only resource the host keeps inside its own package (Android
    // assets, an embedded archive) instead of on disk: the bytes, or "" when it
    // has none. A path ending in '/' is a listing of that directory, one entry
    // per line -- that is how a host that ships its prompts in an APK tells the
    // loader which prompt files exist. Paths are relative to the harness's
    // install root and use '/', e.g. "prompts/assistant.md".
    //
    // Process-wide (no thread_local): reading an asset is a pure lookup.
    std::function<std::string(const std::string&)> readAsset;
};

// Recognised in activate(). The value names the command family; submit() remains the
// only parser (design 3.5).
enum class Func { Wish, Squad, Skill, Compress, EndTask, Approval };

// Logging is all-or-nothing and process-wide (design 6.5): a file sink adds
// loguru's file output; None adds nothing at all, which is the default so a library
// does not leave files behind.
struct Logging {
    enum class Kind { None, File };
    Kind kind = Kind::None;
    std::string path;   // File: the log file to append to
    bool debug = false; // File: false = WARNING and above (a Release binary's own level)
};

// Where the parts of an install live. EVERY field is optional, and an empty field is
// a subsystem that is off -- not "fall back to the exe", because a fallback is how a
// library silently writes into the folder of the program that loads it.
//
// `root` is the projv_files-equivalent folder itself: the writable install root the
// file tools may touch and the path the [ENVIRONMENT] block names.
struct HarnessDirectories {
    std::string root;
    std::string prompts_dir;  // role prompt files (*.md); "" = empty system prompt
    std::string squads_dir;   // squad folders; "" = no squads
    std::string skills_dir;   // skill folders (SKILL.md); "" = none
    std::string pytool_dir;   // python tool folders; "" = none
    std::string sessions_dir; // session databases; "" = none created
    std::string mcp_file;     // mcp.json; "" = no MCP servers
    std::string memory_file;  // memory.md; "" = no memory block, no update_memory
};

// The layout proJV itself uses, for a host that wants the app's behaviour:
//   root/prompts, root/squads, root/skills, root/pytool, root/sessions,
//   root/mcp.json, root/memory.md
HarnessDirectories projvFilesExample(std::string root = "projv_files/");

// One turn as a fake model answers it (testResponder): the prose it says and the
// calls it asks for. Both empty is a legitimate reply ("nothing to say").
struct ScriptedCall {
    std::string name;
    std::string arguments; // JSON object text
};

struct TestReply {
    std::string text;
    std::vector<ScriptedCall> calls;

    TestReply() = default;
    TestReply(std::string t) : text(std::move(t)) {}
};

// One message as the fake model sees the conversation: role and content only.
struct TestMessage {
    std::string role;
    std::string content;
};

// A host capability: a plain function the model may call, described by a schema. The
// parameters are the four the API understands; `run` receives the arguments as the
// JSON text the model produced and returns the text the model will read.
struct ToolParam {
    std::string name;
    std::string type; // "string" | "number" | "integer" | "boolean" | "array" | "object"
    std::string description;
    bool required = false;
};

struct CustomTool {
    std::string name;
    std::string description;
    std::vector<ToolParam> parameters;
    std::function<std::string(const std::string& args)> run;
};

// A fixed context block the host supplies: [ENVIRONMENT] and [PROJECT] are the app's, a
// host may have its own. The engine owns the ORDER (that is the cache-stable prefix); the
// host owns the text (design 02, 3.8).
struct Block {
    std::string name; // "[PROJECT]", "[TAXONOMY]", ...
    std::string text;
};

struct HarnessConfig {
    std::string apiKey;
    // Empty = the engine's default model. (The design wrote "deepseek-pro"; that id
    // does not exist, so the empty string means "whatever the engine defaults to"
    // rather than a literal nobody can resolve.)
    std::string model;
    std::string baseUrl;   // empty = the engine's default endpoint
    std::string workspace; // instance identity, fixed for the harness's lifetime

    // A borrowed process runner (the app owns one per pane; a library host may pass none,
    // and then the harness creates and owns one). Never owned here when set.
    ::IProcessRunner* runner = nullptr;
    // Publish state to the hosting terminal over OSC 7501. Off for a headless host, whose
    // stdout is a data stream.
    bool terminalStatus = false;

    HarnessDirectories dirs;
    // false = persist::NullSink: no database, no sessions directory, the
    // conversation lives in memory (design W4). loadSession() needs true.
    bool persistToDisk = false;
    // /undo for this workspace. Off by default: a library must not copy somebody's
    // working tree on the first turn unless asked.
    bool snapshots = false;
    // This session is a resident assistant pane: it owns the daily root, keeps no /undo
    // store and carries the report tool. One flag, because the three effects are one
    // decision a host makes about a pane (the app's daily pane is the only user).
    bool dailyPane = false;

    ApprovalMode approvalMode = ApprovalMode::Loose;
    // Commands that are already allowed forever, exact text (design 02, 3.3). The
    // engine never invents one: an entry only appears because a host answered Always.
    std::vector<std::string> approvalGrants;
    // Where an Always answer is remembered between runs. Empty (the default) = this
    // process only: a library must not write into the user's files unasked. A path =
    // one command per line, appended, and read back at start-up.
    std::string rememberGrantsIn;
    BuiltinTools builtin = BuiltinTools::All;
    std::vector<CustomTool> customTools;
    // A squad worker gets its tools rebuilt at its own boundary (path A, the
    // default). true = the worker forwards the harness's table instead (path B,
    // design 6.3) -- what a host that supplies one tool table wants.
    bool shareCustomToolsWithChildren = false;

    // Forward the streamed deltas as EventKind::TextDelta/ThinkingDelta. Off still
    // emits the coarse events (turns, tool calls, notices).
    bool stream = false;
    // --- context inputs (design 02, 3.8) ---------------------------------
    // The role prompt is TEXT, not a file: a host with its own prompt store hands the
    // string over. Empty = prompts_dir when one is configured, else a built-in seed.
    std::string role;
    // Fixed context messages, inserted right after the role, in this order. The engine
    // owns the position (it is the cache-stable prefix); the host owns the text.
    std::vector<Block> blocks;
    // Rebuild the per-turn blocks (capability map, memory, TODO, wish) on every turn.
    // Off means "one short conversation, nothing derived" -- what a probe wants.
    bool dynamicBlocks = true;
    // The prompt text of the [MEMORY] block: the header that tells the model what
    // the three fixed sections (Profile / Doing / Achievement) are for. Empty =
    // the built-in text. Only the prompt changes -- the schema, the per-item and
    // per-section caps and the trim order are the engine's and stay.
    std::string memoryPrompt;
    // Host rules the roots cannot express (scoped storage, packaged assets).
    // Empty = the desktop behaviour.
    PlatformHooks platform;
    int maxTokens = 0; // 0 = the engine's default
    double temperature = 0.0;
    std::string reasoningEffort; // none | low | high | max; empty = the engine's default
    size_t contextWindow = 0;    // 0 = derive it from the model
    // Tool-call budget for one conversational turn: how many rounds of tool execution
    // the model may take before tools are taken away and it has to answer in prose.
    // 0 (the default) = no budget at all, exactly the desktop behaviour. When it is
    // set, every request ends with one bare line `[tools left: N/M]` so the model can
    // see the budget go down -- a counter, not advice.
    int maxToolIters = 0;
    // The context-pressure notices the engine appends to the transcript (the 90%
    // checkpoint instruction and the "Context is at ~NK/NK" warning). They are worded
    // for long coding sessions; a host whose turns are short can switch them off.
    // true (the default) is the desktop behaviour.
    bool contextNotices = true;
    // Text added to EVERY request -- after the fixed prefix, never stored in the
    // session or the transcript: for facts that change between turns or between
    // openings of the same session (the user's current location, a per-install
    // instruction). Empty (the default) adds nothing and changes no request.
    std::string turnBlock;
    // Toolchain paths for the tool that needs one (format_file) and for the
    // [ENVIRONMENT] block. Empty = auto-detect / not named.
    std::string cppCompilerPath;
    std::string pythonPath;
    std::string clangFormatPath;
    Logging logging;

    // The no-key seam (design 2.1): when set, every turn of this harness is answered
    // in-process instead of over HTTP. The conversation is handed in so an example
    // can answer differently on the second round -- that is how a tool call and its
    // approval get exercised without an API key.
    std::function<TestReply(const std::vector<TestMessage>&)> testResponder;

    // The same no-key seam one level down: a squad worker's reply, by agent id. `verb`
    // is the tool the round pins, so a fake knows which closing call the engine wants
    // ("report", "submit", ...). Empty = the real API, like every other seam.
    using SquadFake =
        std::function<TestReply(const std::string& verb, const std::vector<TestMessage>&)>;
    std::vector<std::pair<std::string, SquadFake>> squadResponders;
    // config.toml first, then the fields set in code win (design 6.2). Returns false
    // and leaves the struct untouched when the file cannot be read.
    bool loadFromFile(const std::string& path);
};

// Process-wide, idempotent: the first call installs the sink, later calls do
// nothing. Called automatically by the first Harness with cfg.logging set.
void initLogging(const Logging& logging);

// A config for a first run and for an example: the given workspace (default "."), no
// database, no snapshots, no log file -- and, when `apiKey` is empty, a canned answer
// so the program still runs and prints something instead of failing on auth.
//
// Everything else stays at its default, including the directories, so a program built
// in this tree finds the projv_files next to the exe: prompts, the installed squads and
// the skills work as they do in the app.
HarnessConfig demoConfig(const std::string& workspace = std::string("."),
                         const std::string& apiKey = std::string());

// --- programmatic inventories (design 3.3) --------------------------------

struct SquadInfo {
    std::string name;        // the folder name: what "/<name>" takes
    std::string description; // config.json's description (may be empty)
    std::string path;
};

struct SkillInfo {
    std::string name;
    std::string description;
    std::string path;
};

// --- events (design 5) ----------------------------------------------------

enum class EventKind {
    TurnStart,
    TurnEnd,
    TextDelta,
    ThinkingDelta,
    ToolCall,
    ToolResult,
    Diff,
    Notice,
    Phase,
    Usage,
    Error,
    Task,
    SquadEvent,
};

// One event, flattened. A field that does not apply to a kind is empty/zero -- the
// same rule the JSONL stream follows, so a host can render both with one switch.
struct Event {
    EventKind kind = EventKind::Notice;
    // The four fields that make a stream readable, not just parseable: a monotonically
    // increasing sequence per session, which turn it belongs to, which session and model.
    // Without them a host's JSONL is a pile of unlabelled lines.
    int seq = 0;
    std::string turn;
    std::string session;
    std::string model;
    std::string text;     // prose, notice text, error text, tool-argument head
    std::string name;     // tool name
    std::string role;     // squad role
    std::string sub;      // squad event kind: message|vote|document|system
    std::string id;       // tool call id, "bg#N"
    std::string phase;    // idle|streaming|executing_tools|await_approval|error
    std::string reason;   // turn_end reason: idle|error|cancelled|squad_done|...
    std::string path;     // diff path
    std::string cmd;      // background task command
    std::string activity; // background task state
    bool ok = true;       // tool result
    bool hasDiff = false;
    bool hasExit = false; // exit 0 is meaningful for a process
    int exitCode = 0;
    int prompt = 0; // token usage
    int completion = 0;
};

// Who answers "may this command run". Called ON THE TURN THREAD: the turn is blocked
// until it returns true or false. Unset = the policy decides alone (engine auto).
struct ApprovalRequest {
    std::string command; // the exact text that would run
    std::string summary; // the one-line reason the policy asked
};

// The three answers a host can give -- the whole point of design 02 being that the
// engine had only two. `Always` remembers THIS exact command text and stops asking;
// it is refused under ApprovalMode::Strict, which exists to remember nothing.
enum class ApprovalAnswer { Deny, Once, Always };

// What the session is doing, in one value. A host paints this; it does not assemble it
// from five getters (design 02, 3.6).
struct HarnessState {
    std::string phase;    // idle | streaming | executing_tools | await_approval | error
    std::string activity; // the one-line thing happening now (tool name, "Ready", ...)
    int promptTokens = 0;
    int completionTokens = 0;
    int todoOpen = 0;  // items still open in the checklist
    int todoTotal = 0; // items on the checklist at all
    bool wishActive = false;
    bool busy = false;
    // The strings a status line paints. They are here, not derived by the host, because the
    // engine is the only thing that knows them and two front-ends must not guess.
    std::string streamingText;
    std::string reasoningText;
    std::string errorText;
    std::string toolName;
    int toolProgressCurrent = 0;
    int toolProgressTotal = 0;
    bool cancelling = false;
    // How much conversation there is. Counts, not rows: a host that paints "42 messages"
    // must not translate forty-two messages to find out.
    int messageCount = 0;
    int toolMessageCount = 0;
    // Context pressure, for a gauge: 0 low .. 3 critical, plus the two sizes it came from.
    int pressure = 0;
    size_t estimatedTokens = 0;
    size_t windowTokens = 0;
};

// One background task, as a host's dock would draw it (design 02, 3.7).
struct TaskState {
    int id = 0;
    std::string state; // running | done | failed | stopped
    int exitCode = 0;
    bool hasExit = false;
    int bytes = 0;
    std::string command;
};

// One saved session, newest first (design 02, 3.5).
struct SessionEntry {
    std::string path;        // the database file
    std::string title;       // the database's title, may be empty
    long long updatedAt = 0; // unix seconds, for a sort the host can trust
};

// One row of the transcript, as a host paints it. This is the primitive a front-end needs
// to render a conversation without touching the engine's types: it is a copy of the row,
// not a reference to it, so a host that keeps a list cannot be broken by the next turn.
struct ChatItem {
    long long id = 0;                // database row id, stable across a reload
    std::string role;                // user | assistant | tool | system
    std::string text;                // content
    std::string name;                // tool name (role == tool)
    std::string toolCallId;          // pairs a tool row with its call
    std::string reasoning;           // assistant reasoning, may be empty
    std::string diff;                // unified diff of a write, may be empty
    std::string squadRunId;          // groups a squad's rows into one block
    std::vector<ScriptedCall> calls; // the assistant row's tool calls
    // An attached image, as the row carries it: path, mime, and the data URL a renderer
    // needs. Dropping these made an attached image vanish from the transcript.
    struct Image {
        std::string path;
        std::string mime;
        std::string detail;
    };
    std::vector<Image> images;
    int durationMs = 0;
};

// The wish, as a panel paints it (design 02, 3.6). Small on purpose: five numbers and a
// sentence, which is what the status panel shows.
struct WishView {
    bool active = false;
    bool blocked = false;
    std::string blockReason;
    std::string objective;
    int passes = 0;
    int idleRounds = 0;
    int decisions = 0;
};

// The command waiting for an answer, for a host that draws the dialog itself. Empty
// command = nothing is waiting.
struct PendingApproval {
    std::string command;
    std::string summary;
    bool canAlways = false; // false under ApprovalMode::Strict
};

// The checklist, as a host draws it (design 02, 3.6): the markdown body plus what the
// engine remembers about it. Small on purpose -- the dock shows three lines, not a model.
struct TodoView {
    std::string pending;             // the checklist markdown, "" when none
    std::vector<std::string> briefs; // one line per completed step
    std::string overview;            // archived work, for the panel
};

// One squad agent's row in the dock.
struct SquadAgentState {
    std::string id;
    std::string name;
    std::string activity;
    std::string message;
    int messages = 0;
};

// The squad run this session is executing right now (read-only snapshot).
// `running` is true from the moment the run starts until the run ends (done, cancelled,
// failed or with no events at all); name / topic / runId are what it was started with
// and are empty when nothing runs. runId is the "squad-<epoch-ms>" the run stamps on
// every message it writes (ChatItem::squadRunId), so a host can bind a card to the run.
// One session runs at most one squad at a time, so this is the current run, not history.
struct SquadRunView {
    bool running = false;
    std::string name;  // installed squad folder name ("bigbang")
    std::string topic; // the topic this run was started with
    std::string runId; // "squad-<epoch-ms>", the id on the run's messages
};

// One MCP server, for the settings dialog.
struct McpServerState {
    std::string name;
    std::string description;
    bool enabled = false;
    bool trusted = false;
    int pid = 0;
    std::vector<std::string> tools; // short names
    // What the settings dialog shows beside the name: which protocol it speaks, whether
    // the handshake succeeded, and why it failed. A host that paints a server row needs
    // these three, and deriving them is impossible from outside the manager.
    std::string protocol;  // stateful | stateless
    std::string connState; // connecting | ready | failed | stopped
    std::string lastError;
};

// One session: one workspace, one agent, one tool table, one serialized turn queue.
// Not copyable, not movable: it owns a worker thread and a platform process runner.
class Harness {
  public:
    explicit Harness(const HarnessConfig& cfg);
    ~Harness();

    Harness(const Harness&) = delete;
    Harness& operator=(const Harness&) = delete;

    // false when initialize() failed; error() says why. A harness that failed still
    // destructs safely.
    bool ok() const;
    const std::string& error() const;
    const std::string& workspace() const;

    // --- the three ways in (design 3.1) ----------------------------------
    // One conversation turn, blocking, no command parsing: "/usr/bin is gone" is a
    // question here. Empty on failure -- askError() says why.
    std::string ask(const std::string& text);
    const std::string& askError() const;
    // Queue a line and return: runs now if idle, otherwise after the current turn.
    // pendingCount() is what is still queued.
    void submitAsync(const std::string& text);
    // Attach an image to the next turn. A separate call because an image is neither
    // an object identity nor a plain string (design 3.4). False when the file is not
    // a readable image of a supported kind -- the reason lands in askError().
    bool appendImage(const std::string& path, const std::string& prompt = std::string());

    // --- structured command assembly (design 3.2/3.5) --------------------
    // activate() builds the canonical command line out of values the engine itself
    // listed, then hands it to the ONE parser (submit). The name in a squad or skill
    // therefore cannot be mistyped, and no second parsing path exists.
    bool activate(Func f, const std::string& payload = std::string());
    bool activate(Func f, const SquadInfo& squad, const std::string& demand);
    bool activate(Func f, const SkillInfo& skill, const std::string& text = std::string());

    // Give the model one more host function, mid-session. Idle only (between turns):
    // the table the turn thread reads is not locked, and a tool arriving mid-turn would
    // race it -- so this refuses and says why instead. False when the tool is empty or
    // a turn is running.
    bool use(const CustomTool& tool);

    std::vector<SquadInfo> listSquads() const;
    std::vector<SkillInfo> listSkills() const;

    // --- session state ---------------------------------------------------
    bool loadSession(const std::string& dbPath); // needs persistToDisk
    // Saved sessions, newest first. Empty when this harness does not persist.
    std::vector<SessionEntry> sessions() const;
    // Open a saved session by path: creates it when it is missing, loads it when it is
    // there. Needs persistToDisk -- see loadSession().
    bool openSession(const std::string& dbPath);
    bool canUndo() const;
    // Turns this harness has completed (ask + submitAsync + activate). The SDK's own
    // count, so a host can assert "one line in, one turn out" without reading events.
    int turns() const;
    // The current state, for a host that polls instead of subscribing.
    HarnessState state() const;
    // Background tasks in this session, newest last (running, done, failed, stopped).
    std::vector<TaskState> tasks() const;
    // Rows of the transcript after `afterId`, oldest first. The primitive behind a chat
    // view: the host paints these, it never sees a Message.
    std::vector<ChatItem> transcriptSince(long long afterId) const;
    // The wish, if one is running.
    WishView wish() const;
    // What is waiting for an approval answer right now (empty command = nothing).
    PendingApproval pendingApproval() const;
    // The checklist, as values.
    TodoView todo() const;
    // Squad rows for a dock, and the squads installed in this session's directory.
    std::vector<SquadAgentState> squadAgents() const;
    std::string squadStatus() const;
    // The squad run this session is executing right now (running / name / topic / runId).
    SquadRunView squadRun() const;
    std::vector<std::string> installedSquads() const;
    // MCP servers this session knows about, for a settings dialog.
    std::vector<McpServerState> mcpServers() const;
    void setMcpEnabled(const std::string& name, bool enabled);
    // Restart one server's worker (the dialog's "restart" action). False when idle rules
    // refuse (a turn is running) or the name is unknown.
    bool restartMcp(const std::string& name);
    // Run an installed squad by name ("/<name> <topic>" without the parsing). The shell of
    // an app uses this: it has a name from a list, not a SquadInfo.
    bool startSquad(const std::string& name, const std::string& topic,
                    const std::string& rawInput = std::string());
    // The role prompt, replaced while idle (an app's "/prompt" switch keeps the history
    // and rewrites the first system message). False when a turn is running.
    bool setRole(const std::string& text);
    // The model and the approval mode, changed while idle (an app's settings dialog).
    bool setModel(const std::string& model);
    // The model list, fetched by the engine. `refreshModels` is asynchronous; `models`
    // returns what has arrived so far and `modelsLoading` says whether a fetch is running.
    std::vector<std::string> models() const;
    void refreshModels();
    bool modelsLoading() const;
    // The approval mode, changed while idle (an app's settings dialog).
    bool setApprovalMode(ApprovalMode mode);
    // Debug seam for a headless run: the serialized request body of every model call, before
    // it is sent. Unset in every normal host.
    std::function<void(const std::string&)> onRequestBody;

    // --- approval grants (design 02, 3.3) --------------------------------
    // What is allowed forever right now, exact command texts. Clearing forgets them
    // for this process and (when rememberGrantsIn is set) in that file too.
    std::vector<std::string> grants() const;
    void clearGrants();
    // Whether this harness writes a session database at all. A controller that would
    // switch databases per day (DailyScheduler) reads it once instead of guessing.
    bool persistsToDisk() const;
    void newChat();
    size_t pendingCount() const;
    bool isBusy() const;
    // Wait until the queue is empty and no turn is running. ask() does not need it
    // (it already waited); a submitAsync() caller does.
    void waitIdle();
    void cancel();
    bool turnFailed() const;
    const std::string& turnError() const;

    // --- callbacks -------------------------------------------------------
    std::function<void(const Event&)> onEvent;
    std::function<void(const std::string&)> onNotice;
    std::function<void()> onTurnComplete;
    std::function<bool(const ApprovalRequest&)> onApproval;
    // The three-state answer. Preferred over onApproval when set (Always is only
    // expressible here); both are called on the turn thread, and the turn waits.
    std::function<ApprovalAnswer(const ApprovalRequest&)> onApprovalAnswer;
    // The session's state, pushed whenever it changes (phase, tool, tokens, TODO).
    std::function<void(const HarnessState&)> onState;
    // A background task's state changed. A task that finishes while the harness is idle
    // also starts a turn on its own, so this fires without a new user message.
    std::function<void(const TaskState&)> onTask;
    std::function<void(const std::string&, const std::string&)> onPhase; // phase, message

  private:
    struct Impl;
    std::unique_ptr<Impl> impl_;
};

// --- driving multi-agent workflows without a Harness (design E6) ----------

// A tool table a host fills itself, so a SquadRunner can run over it directly. This
// is path B (design 6.3): the workers forward this table instead of having their
// own tools rebuilt at their boundary.
class ToolTable {
  public:
    ToolTable();
    ~ToolTable();
    ToolTable(const ToolTable&) = delete;
    ToolTable& operator=(const ToolTable&) = delete;

    void registerTool(const CustomTool& tool);
    std::vector<std::string> names() const;
    // Internal: the engine table behind this one. `void*` on purpose -- this header
    // stays free of engine types, and src/sdk/squad_sdk.cpp is the only caller, which
    // casts it back. Not part of the surface a host uses.
    void* handle() const;

  private:
    struct Impl;
    std::unique_ptr<Impl> impl_;
};

struct SquadRoleEvent {
    std::string role;
    std::string kind; // message | vote | document | system
    std::string text;
};

// One squad run, on the calling thread. No Harness, no SessionRuntime: this is the
// engine's orchestrator as a library, which is the point of E6.
class SquadRunner {
  public:
    SquadRunner(const HarnessConfig& cfg, ToolTable* tools,
                const std::string& sharedContext = std::string());
    ~SquadRunner();
    SquadRunner(const SquadRunner&) = delete;
    SquadRunner& operator=(const SquadRunner&) = delete;

    // Where the squad folders are. Default: cfg.dirs.squads_dir. A missing folder is
    // an error from run(), not from construction.
    void setSquadsDir(const std::string& dir);

    void run(const std::string& squadName, const std::string& topic);
    void cancel();

    // Scripted replies, per agent id (no API key needed): the same seam the engine's
    // own tests use. `verb` is the tool the round forces, if any.
    void setResponder(
        const std::string& agentId,
        std::function<TestReply(const std::string& verb, const std::vector<TestMessage>&)> fn);

    // Where the run's outcome lives. `reason` is empty on success, else why not.
    bool converged() const;
    int lastRounds() const;
    const std::string& lastDoc() const;
    const std::string& reason() const;

    std::function<void(const SquadRoleEvent&)> onEvent;
    std::function<void(const std::string&)> onProgress;

  private:
    struct Impl;
    std::unique_ptr<Impl> impl_;
};

// --- daily: a controller that drives a Harness (design E5) ----------------

// routine.json, as a value. This is the file's schema, not an internal type: a host
// that builds a routine in code and a user who edits the file produce the same thing.
struct DailyTaskDef {
    std::string id;
    std::string period; // daily | weekly | monthly | yearly
    std::string at;     // "HH:MM", local time
    int weekday = -1;   // weekly: 0 = Sunday .. 6 = Saturday
    int day = -1;       // monthly: 1..31 | yearly: 1..31
    int month = -1;     // yearly: 1..12
    std::string prompt;
    std::string instructions; // optional file, relative to the daily root
    std::string output;       // template, relative to the daily root
    std::string format;
    std::string absorb;             // daily | weekly | monthly, or empty
    std::string cleanup = "llm";    // llm | keep
    std::string covers = "current"; // current | previous
};

struct DailyRoutine {
    std::string paneTitle = "Daily";
    // Per-day databases kept, and the one switch that matters here (design 8.3):
    //   > 0 -- a new YYYY-MM-DD.db per day, the last N kept;
    //   == 0 -- ONE database, never rolled and never pruned.
    int dbDays = 7;
    std::vector<DailyTaskDef> tasks;
};

// Parse routine.json. False + `error` when the text is not a routine.
bool parseRoutine(const std::string& json, DailyRoutine& out, std::string& error);
DailyRoutine parseRoutine(const std::string& json); // throws std::runtime_error
std::string readFileText(const std::string& path);  // "" when unreadable

// A task that is due, as onDue() receives it. `submission` is the line the scheduler
// built (task header, prompt, output path, format) and what it submits by default;
// `prompt` is the task's own text, for a hook that wants to drive something else.
struct DueTask {
    std::string id;
    std::string period;
    std::string prompt;
    std::string submission;
};

// The controller. It owns the daily root, the routine and the state stamp; it drives
// a plain Harness and knows nothing about turns. Daily is the OUTER driver (when a
// turn starts); the turn chain inside the engine is the inner one (E4) -- the two are
// orthogonal and compose.
class DailyScheduler {
  public:
    // `dailyRoot` empty = <workspace>/projv_files/daily.
    DailyScheduler(Harness& harness, const DailyRoutine& routine,
                   const std::string& dailyRoot = std::string());
    // The routine comes from <dailyRoot>/routine.json and is re-read whenever that file
    // changes -- how the Studio daily pane has always been driven.
    DailyScheduler(Harness& harness, const std::string& dailyRoot);
    ~DailyScheduler();
    DailyScheduler(const DailyScheduler&) = delete;
    DailyScheduler& operator=(const DailyScheduler&) = delete;

    const std::string& root() const;
    const std::string& error() const;
    const std::string& title() const; // the routine's paneTitle ("Daily" before the first read)
    int dbDays() const;

    // Called when a task comes due, BEFORE the default submit. Set it to drive the
    // turn yourself (h.submitAsync(t.submission) or anything else); leave it unset
    // and the scheduler submits `submission` through the harness.
    std::function<void(const DueTask&)> onDue;

    // The host's submit, used instead of the default harness->submitAsync(line).
    // Return true when the line was accepted (counts as a fired task). A host sets
    // this to refuse a submit for a reason of its own (Studio: a snapshot run).
    std::function<bool(const std::string&)> onSubmit;

    // The host's own "new conversation" for a new day, called after the busy check and
    // BEFORE the day database is opened. Unset = harness->newChat() (a fresh
    // conversation carrying the harness's current role). Studio points it at
    // SessionRuntime::newChat plus its prompt refresh, which also resets its view.
    std::function<void()> onNewDay;

    // Driver notes (a submission, a pruned report, a routine parse error), in addition
    // to error(). Studio appends them to the pane's transcript.
    std::function<void(const std::string&)> onNotice;

    // One poll, deterministic: `nowMs` is a monotonic millisecond clock, and the poll
    // throttles itself to one per minute the way the app's driver does. Returns how
    // many tasks fired. The host owns the clock and the thread: call this from its
    // frame loop or its own timer (a background thread of our own was removed
    // 2026-12-20 -- it raced the harness worker on the day database).
    int pollOnce(long long nowMs);

    // Pin the wall clock the schedule is evaluated against (a test/example seam;
    // weekday -1 = derive from the date). Cleared by clearClock().
    void setClock(int year, int month, int day, int hour, int minute, int weekday = -1);
    void clearClock();

    // The day database in use ("YYYY-MM-DD.db"), "" before the first poll.
    const std::string& currentDay() const;

  private:
    struct Impl;
    std::unique_ptr<Impl> impl_;
};

} // namespace projv
