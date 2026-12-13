// ask -- the smallest useful program: one call, one answer.
//
//   ask            no key: demoConfig() answers with its built-in canned reply
//   ask sk-...      the same two lines over real HTTP
#include <projv/sdk.h>

#include <cstdio>

int main(int argc, char** argv) {
    projv::Harness h(projv::demoConfig(".", argc > 1 ? argv[1] : ""));
    std::printf("%s\n", h.ask("Hello proJV").c_str());
}
