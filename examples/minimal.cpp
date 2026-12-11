// 最小可用：一个 Harness，一次 ask()。没有断言、没有临时目录、没有配置。
//
//   minimal             不需要 key：进程内的假回复
//   minimal sk-...      同一个程序，走真 HTTP
//
// 这不是验收文件（验收在 e1_hello … e6_squad，它们带断言、失败退出非零）。这一个
// 是"它到底有多简单"的答案，也是设计文档 3.1 承诺的那几行——下面 argc>1 那段就是
// 原样的四行，编译得过的四行。
#include <projv/sdk.h>

#include <cstdio>
#include <string>
#include <vector>

int main(int argc, char** argv) {
    if (argc > 1) {
        projv::Harness h({.apiKey = argv[1], .workspace = "."});
        std::printf("%s\n", h.ask("Hello proJV").c_str());
        return h.ok() ? 0 : 1;
    }
    projv::HarnessConfig cfg;
    cfg.workspace = ".";
    cfg.testResponder = [](const std::vector<projv::TestMessage>&) {
        return projv::TestReply("hi from proJV (no key needed)");
    };
    projv::Harness h(cfg);
    std::printf("%s\n", h.ask("Hello proJV").c_str());
    return h.ok() ? 0 : 1;
}
