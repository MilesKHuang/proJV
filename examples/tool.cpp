// tool -- give the model one of your own functions. That is the whole custom-tool API.
//
// The model may call it whenever it decides to; the return value is what it reads.
#include <projv/sdk.h>

#include <cstdio>
#include <ctime>

int main(int argc, char** argv) {
    projv::Harness h(projv::demoConfig(".", argc > 1 ? argv[1] : ""));

    h.use({"local_time", "Return the current local time as text.", {},
           [](const std::string&) {
               const std::time_t now = std::time(nullptr);
               char buf[64];
               std::strftime(buf, sizeof(buf), "%Y-%m-%d %H:%M:%S", std::localtime(&now));
               return std::string(buf);
           }});

    std::printf("%s\n", h.ask("What time is it here? Use your local_time tool.").c_str());
}
