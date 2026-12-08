#include "kerosene.h"
#include <cstdio>
#include <share.h>

namespace inputMode {
namespace {
// Read the host's decision. F5 is ignored in the settings menu and while rebinding keys.
struct ModeLog {
    FILE* file = nullptr;
    std::string partial;
    ~ModeLog() { if (file) fclose(file); }

    int poll() {
        if (!file) {
            const auto path = util::moduleDir() + L"..\\logs\\play.log.err";
            file = _wfsopen(path.c_str(), L"rb", _SH_DENYNO);
            if (file) _fseeki64(file, 0, SEEK_END); // A hot reload must not replay old toasts.
            return -1;
        }
        clearerr(file);
        char buffer[1024];
        int mode = -1;
        for (int i = 0; i < 32 && fgets(buffer, sizeof(buffer), file); ++i) {
            partial += buffer;
            if (partial.back() != '\n') {
                if (partial.size() > 4096) partial.erase(0, partial.size() - 256);
                continue;
            }
            if (partial.find("mouse: force on-foot mode toggled (F5)") != std::string::npos) {
                if (partial.find("active=true") != std::string::npos) mode = 1;
                else if (partial.find("active=false") != std::string::npos) mode = 0;
            }
            partial.clear();
        }
        return mode;
    }
};
}

void draw(double now) {
    static ModeLog log;
    static double nextPoll = 0, visibleUntil = 0;
    static const char* label = nullptr;
    if (now >= nextPoll) {
        int mode = log.poll();
        nextPoll = now + (log.file ? 0.12 : 1.0);
        if (mode >= 0) {
            label = mode ? "F5  |  Mod pe jos" : "F5  |  Mod automat";
            visibleUntil = now + 3.0;
            util::log("HUD: %s", label);
        }
    }
    if (label && now < visibleUntil) {
        drawRect(0.422f, 0.078f, 0.156f, 0.038f, 0x11151DEE);
        drawText(label, 0.50f, 0.084f, 0.023f, 0xFFFFFFFF, 1);
    }
}
}
