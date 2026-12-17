// proJV -- Linux process runner (fork/exec + pipe + killpg)
#include "platform/process/iprocess_runner.h"
#include "common/shell_output.h"

#ifndef _WIN32
#include <unistd.h>
#include <sys/wait.h>
#include <sys/types.h>
#include <signal.h>
#include <fcntl.h>
#include <poll.h>
#include <cstring>
#include <thread>
#include <mutex>
#include <chrono>
#include <cstdlib>
#include <cerrno>

static constexpr int kPollMs = 100;

class ProcessRunnerLinux : public IProcessRunner {
  public:
    ProcessResult Run(const ProcessConfig& cfg) override {
        ProcessResult result;
        // Serialize the whole process lifetime on purpose: there is one runner
        // per proJV process and Cancel() can only target the current child.
        // An external program cannot be trusted to notice ESC, so a second
        // concurrent child is not allowed. Concurrent squad workers must use
        // in-process tools instead of the runner. See iprocess_runner.h.
        std::lock_guard<std::mutex> lock(mutex_);

        // Build command: block git interactive prompts, cd to workDir
        std::string fullCmd = "export GIT_TERMINAL_PROMPT=0; "
                              "export GCM_INTERACTIVE=Never; "
                              "export GIT_ASKPASS=; "
                              "export SSH_ASKPASS=; "
                              "export CORE_ASKPASS=; ";
        if (!cfg.workDir.empty()) fullCmd += "cd \"" + cfg.workDir + "\" && ";
        fullCmd += cfg.command;

        // Create pipes (stdin, stdout, stderr)
        int inPipe[2] = {-1, -1};
        int outPipe[2] = {-1, -1};
        int errPipe[2] = {-1, -1};

        if (pipe(outPipe) < 0 || pipe(errPipe) < 0) {
            result.stdout_ = "Error: pipe() failed";
            return result;
        }
        if (!cfg.stdinContent.empty() && pipe(inPipe) < 0) {
            close(outPipe[0]);
            close(outPipe[1]);
            close(errPipe[0]);
            close(errPipe[1]);
            result.stdout_ = "Error: stdin pipe() failed";
            return result;
        }

        pid_t pid = fork();
        if (pid < 0) {
            result.stdout_ = "Error: fork() failed";
            return result;
        }

        if (pid == 0) {
            // === CHILD ===
            setpgid(0, 0); // new process group for killpg

            dup2(outPipe[1], STDOUT_FILENO);
            dup2(errPipe[1], STDERR_FILENO);
            if (!cfg.stdinContent.empty()) {
                dup2(inPipe[0], STDIN_FILENO);
            } else {
                int devnull = open("/dev/null", O_RDONLY);
                if (devnull >= 0) {
                    dup2(devnull, STDIN_FILENO);
                    close(devnull);
                }
            }

            // Close all pipe fds (child only needs stdio dupes)
            close(outPipe[0]);
            close(outPipe[1]);
            close(errPipe[0]);
            close(errPipe[1]);
            if (!cfg.stdinContent.empty()) {
                close(inPipe[0]);
                close(inPipe[1]);
            }

            if (!cfg.workDir.empty()) chdir(cfg.workDir.c_str());

            for (auto& [k, v] : cfg.extraEnv)
                setenv(k.c_str(), v.c_str(), 1);

            execl("/bin/sh", "sh", "-c", fullCmd.c_str(), (char*)nullptr);
            _exit(127); // execl failed
        }

        // === PARENT ===
        close(outPipe[1]);
        close(errPipe[1]);
        if (!cfg.stdinContent.empty()) close(inPipe[0]);

        // Write stdin
        if (!cfg.stdinContent.empty()) {
            ssize_t n = write(inPipe[1], cfg.stdinContent.data(), cfg.stdinContent.size());
            (void)n;
            close(inPipe[1]);
        }

        pid_ = pid;
        cancelled_ = false;

        // Reader thread. poll() with a timeout, not one blocking read(): a
        // descendant that inherited the write ends keeps the pipe open, and the
        // wait below must be able to give up on it (readerStop).
        std::string out, err;
        std::mutex outMtx;
        std::atomic<bool> readerDone{false};
        std::atomic<bool> readerStop{false};

        std::thread reader([&]() {
            char buf[4096];
            bool outOpen = true, errOpen = true;
            while ((outOpen || errOpen) && !readerStop.load()) {
                struct pollfd p[2];
                int n = 0, idxOut = -1;
                if (outOpen) {
                    p[n].fd = outPipe[0];
                    p[n].events = POLLIN;
                    p[n].revents = 0;
                    idxOut = n++;
                }
                if (errOpen) {
                    p[n].fd = errPipe[0];
                    p[n].events = POLLIN;
                    p[n].revents = 0;
                    n++;
                }
                const int r = poll(p, static_cast<nfds_t>(n), kPollMs);
                if (r < 0) {
                    if (errno == EINTR) continue;
                    break;
                }
                if (r == 0) continue;
                for (int i = 0; i < n; ++i) {
                    if (!(p[i].revents & (POLLIN | POLLHUP | POLLERR))) continue;
                    const ssize_t got = read(p[i].fd, buf, sizeof(buf) - 1);
                    if (got > 0) {
                        buf[got] = '\0';
                        std::lock_guard<std::mutex> lk(outMtx);
                        if (i == idxOut)
                            out += buf;
                        else
                            err += buf;
                    } else if (got == 0 || (errno != EINTR && errno != EAGAIN)) {
                        if (i == idxOut)
                            outOpen = false;
                        else
                            errOpen = false;
                    }
                }
            }
            readerDone.store(true);
        });

        // Wait loop
        size_t lastSize = 0;
        auto lastOut = std::chrono::steady_clock::now();
        auto deadline = cfg.timeoutMs > 0 ? std::chrono::steady_clock::now() +
                                                std::chrono::milliseconds(cfg.timeoutMs)
                                          : std::chrono::steady_clock::time_point::max();

        while (true) {
            int status;
            pid_t w = waitpid(pid, &status, WNOHANG);
            if (w > 0) {
                if (WIFEXITED(status))
                    result.exitCode = WEXITSTATUS(status);
                else if (WIFSIGNALED(status))
                    result.exitCode = 128 + WTERMSIG(status);
                break;
            }

            if (cancelled_) {
                killpg(pid, SIGTERM);
                // Wait up to 2s for graceful shutdown
                for (int i = 0; i < 20; i++) {
                    usleep(100000);
                    if (waitpid(pid, &status, WNOHANG) > 0) break;
                }
                if (waitpid(pid, &status, WNOHANG) == 0) killpg(pid, SIGKILL);
                waitpid(pid, &status, 0);
                result.cancelled = true;
                break;
            }

            {
                std::lock_guard<std::mutex> lk(outMtx);
                if (out.size() > lastSize) {
                    lastSize = out.size();
                    lastOut = std::chrono::steady_clock::now();
                }
            }

            auto now = std::chrono::steady_clock::now();
            if (now > deadline) {
                killpg(pid, SIGKILL);
                waitpid(pid, &status, 0);
                result.timedOut = true;
                break;
            }
            if (cfg.idleTimeoutMs > 0 &&
                (now - lastOut) > std::chrono::milliseconds(cfg.idleTimeoutMs)) {
                killpg(pid, SIGKILL);
                waitpid(pid, &status, 0);
                result.timedOut = true;
                break;
            }

            usleep(kPollMs * 1000);
        }

        // The wait loop has ended: the direct child exited or was terminated.
        // What is left of its process group is a detached descendant -- an
        // `adb` command auto-starts the adb server that way -- and it may have
        // inherited the write ends of the pipes. read() reaches EOF only when
        // every writer is gone, so joining the reader without a bound would
        // block Run() forever: past the deadline and past Cancel(), which are
        // only checked inside the loop above. Reap the group first; this is
        // the same kill the timeout branch already does.
        killpg(pid, SIGKILL);

        // Even after the reap the reader could still be waiting if some
        // process left the group. Bound this wait with the same deadline and
        // cancel rules as the child; if it still has not seen EOF, tell the
        // reader to stop (readerStop) instead of joining forever.
        while (!readerDone.load()) {
            if (cancelled_) {
                result.cancelled = true;
                break;
            }
            if (std::chrono::steady_clock::now() > deadline) {
                result.timedOut = true;
                break;
            }
            usleep(kPollMs * 1000);
        }
        readerStop.store(true);
        reader.join();
        close(outPipe[0]);
        close(errPipe[0]);
        pid_ = 0;

        // stdout_ stays interleaved (as before) so nothing disappears for callers
        // that only read it; stderr_ now actually carries stderr, which is what
        // ProcessResult promised and what python_tool_manager reads. On Windows
        // the two streams share one pipe, so stderr_ stays empty there and
        // callers fall back to stdout_ (see ProcessResult in the header).
        result.stdout_ = out + err;
        while (!result.stdout_.empty() &&
               (result.stdout_.back() == '\n' || result.stdout_.back() == '\r'))
            result.stdout_.pop_back();
        // Memory guard only, and it keeps the TAIL: display shaping is exec_shell's
        // job (tools/shell_output). Truncating the head here used to hide every
        // build verdict, because the compiler prints it last.
        shell_output::keepTailWithMiddleNotice(result.stdout_, shell_output::kRunnerKeepBytes);
        result.stderr_ = err;
        while (!result.stderr_.empty() &&
               (result.stderr_.back() == '\n' || result.stderr_.back() == '\r'))
            result.stderr_.pop_back();
        shell_output::keepTailWithMiddleNotice(result.stderr_, shell_output::kRunnerKeepBytes);
        return result;
    }

    void Cancel() override { cancelled_ = true; }

    int CurrentPid() const override { return static_cast<int>(pid_); }

  private:
    std::mutex mutex_;
    std::atomic<bool> cancelled_{false};
    pid_t pid_ = 0;
};

IProcessRunner* CreateProcessRunner() {
    return new ProcessRunnerLinux();
}
#endif
