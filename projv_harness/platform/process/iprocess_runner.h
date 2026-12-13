// proJV -- Process abstraction interface
// Windows: CreateProcess + Job Object  /  Linux: fork/exec + setpgid
#pragma once
#include <string>
#include <map>
#include <atomic>

// Unified subprocess timeout policy, shared by every execution path
// (exec_shell and pytool). Single source of truth: default == max, because
// long local inference and cold model loads legitimately run for tens of
// minutes. Callers may ask for LESS (fail faster), never more.
constexpr int kProcessTimeoutMs = 1800000; // 30 minutes

struct ProcessConfig {
    std::string command;      // shell command to execute
    std::string workDir;      // working directory (empty = inherit)
    std::string stdinContent; // optional stdin data
    int timeoutMs = 0;        // total wall-clock timeout; 0 = no timeout
    int idleTimeoutMs = 0;    // max silence between output; 0 = disabled
    std::map<std::string, std::string> extraEnv;
};

struct ProcessResult {
    std::string stdout_;
    // Real stderr on POSIX (its own pipe). On Windows the child's stderr shares
    // the stdout pipe, so this stays empty and callers must fall back to
    // stdout_ -- every stderr_ reader in this tree does exactly that.
    std::string stderr_;
    int exitCode = 0;
    bool timedOut = false;
    bool cancelled = false;
};

class IProcessRunner {
  public:
    virtual ~IProcessRunner() = default;

    // Synchronous: blocks until process exits, times out, or is cancelled.
    //
    // DESIGN NOTE -- do not "fix" the serialization:
    //   Run() holds the runner-wide lock for the entire lifetime of the child
    //   process, and one runner never has more than one child. That is
    //   intentional:
    //     - an external program cannot be relied on to receive ESC, so only one
    //       child per runner may exist at a time;
    //     - Cancel() targets "this runner's current process", which is only
    //       meaningful while one process owns that runner;
    //     - a hung command must never be able to wedge a second caller of the
    //       same runner.
    //   Anything that needs real concurrency (squad workers, file tools) must
    //   use the in-process tools, never the runner. Do not turn this into a
    //   pool, and do not drop the lock.
    //
    // WHO OWNS A RUNNER (read before adding one): the TUI and the headless paths
    // own exactly one for the whole process. The studio owns one PER PANE
    // (studio_app.h, Pane::runner), because a shared runner made one pane's ESC
    // cancel another pane's shell -- Cancel() has no pane in it, only the
    // runner. Per-pane ownership does not relax anything above: each runner is
    // still serial, still locked for the whole child, still cancels only its own
    // child. Adding a runner means adding an owner, never a pool.
    virtual ProcessResult Run(const ProcessConfig& cfg) = 0;

    // Signal the running process to terminate.
    // Windows: TerminateJobObject / Linux: killpg(SIGTERM) -> SIGKILL.
    virtual void Cancel() = 0;

    // The pid of the child currently running, or 0 when the runner is idle. Used by
    // a host that samples resource use per session: the runner is one child at a
    // time, so this pid belongs to the session whose turn is executing it.
    virtual int CurrentPid() const { return 0; }
};

// Factory: platform-specific implementation
IProcessRunner* CreateProcessRunner();
