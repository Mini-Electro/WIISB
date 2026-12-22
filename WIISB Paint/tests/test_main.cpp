#include "harness.h"
#include <QApplication>
#include <cstring>

int main(int argc, char** argv) {
    qputenv("QT_QPA_PLATFORM", "offscreen");
    QApplication app(argc, argv);
    std::string filter;
    bool list = false;
    for (int i = 1; i < argc; ++i) {
        if (!std::strcmp(argv[i], "--list")) list = true;
        else if (!std::strcmp(argv[i], "--filter") && i + 1 < argc) filter = argv[++i];
    }
    int run = 0, failed = 0;
    for (auto& t : registry()) {
        if (list) { std::printf("%s\n", t.name); continue; }
        if (!filter.empty() && std::string(t.name).find(filter) == std::string::npos) continue;
        const int before = failures();
        std::printf("[ RUN  ] %s\n", t.name);
        std::fflush(stdout);
        t.fn();
        ++run;
        if (failures() != before) { ++failed; std::printf("[ FAIL ] %s\n", t.name); }
        else std::printf("[  OK  ] %s\n", t.name);
    }
    if (list) return 0;
    std::printf("\n%d tests, %d failed, %d checks\n", run, failed, checks());
    return failed ? 1 : 0;
}
