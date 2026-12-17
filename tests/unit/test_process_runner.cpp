// proJV tests -- the process runner's completion rule.
//
// Run() blocks until the direct child exits, times out or is cancelled. A process
// the command started (an auto-started `adb` server, a `sleep &`) inherits the
// write end of the stdout pipe and can outlive the child: once the child exited,
// the runner has to reap it instead of waiting forever for the pipe's EOF.
#include "doctest.h"

#include "platform/process/iprocess_runner.h"

#include <chrono>

TEST_CASE("process runner: a leftover descendant holding stdout does not block Run()") {
    IProcessRunner* runner = CreateProcessRunner();
    REQUIRE(runner != nullptr);

    ProcessConfig cfg;
#ifdef _WIN32
    // `start /b` returns at once and leaves ping running; ping inherits the
    // write end of the stdout pipe from cmd.exe, as an adb server does.
    cfg.command = "start /b ping -n 20 127.0.0.1 >nul";
#else
    // The shell exits at once; the background sleep keeps the write end open.
    cfg.command = "sleep 20 &";
#endif
    cfg.timeoutMs = 60000;

    const auto start = std::chrono::steady_clock::now();
    const ProcessResult res = runner->Run(cfg);
    const double seconds =
        std::chrono::duration<double>(std::chrono::steady_clock::now() - start).count();
    delete runner;

    CHECK(res.exitCode == 0);
    CHECK_FALSE(res.timedOut);
    // Before the fix this blocked in reader.join() until the descendant exited
    // (~20 s) -- and forever if it never did.
    CHECK(seconds < 10.0);
}
