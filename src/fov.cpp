#include "fov.h"

#include <cmath>

#include "gamesettings.h"
#include "log.h"

namespace {

constexpr float kSame = 0.0005f;  // two FOVScale values this close are the same
constexpr float kMinScale = 0.3f, kMaxScale = 3.0f;  // a FOVScale outside this is not one

bool g_applied = false;     // ours is in the game's settings
float g_written = 0;        // what we wrote last
float g_gameScale = 1.0f;   // the game's own FOVScale (to give back)
bool g_gameAuto = false;    // the game's own AutoFOV
bool g_loggedMissing = false;
float g_loggedWant = 0;

}  // namespace

namespace fov {

void Update(float want) {
    float cur = 0;
    bool autoOn = false;
    if (!gamesettings::ReadFov(cur, autoOn)) {
        if (want > 0 && !g_loggedMissing && gamesettings::Find()) {
            g_loggedMissing = true;  // found but no object yet (title screen): normal, said once
            LOG("field of view: the game's settings object is not there yet; waiting");
        }
        return;
    }
    if (cur < kMinScale || cur > kMaxScale) return;  // not filled from ACOdyssey.ini yet (0 early on): wait
    if (want > 0) {
        if (!g_applied) {
            g_gameScale = cur, g_gameAuto = autoOn, g_applied = true;
            LOG("field of view: the game's own setting is %.0f %%%s; ours is %.0f %%", cur * 100, autoOn ? " (AutoFOV on)" : "", want * 100);
        } else if (std::fabs(cur - g_written) > kSame || autoOn) {
            if (std::fabs(cur - g_written) > kSame) g_gameScale = cur;
            if (autoOn) g_gameAuto = true;
            LOG("field of view: the game's setting changed to %.0f %%%s; ours stays %.0f %%", cur * 100, autoOn ? " (AutoFOV on)" : "", want * 100);
        }
        if (std::fabs(cur - want) > kSame || autoOn) {
            if (gamesettings::WriteFov(want, false)) g_written = want;
        } else {
            g_written = want;  // already ours (the game's own may be the same): nothing to write, nothing changed
        }
        if (std::fabs(want - g_loggedWant) > kSame) {  // ours set or changed (Mod Menu)
            g_loggedWant = want;
            LOG("field of view: ours %.0f %% in the game's setting", want * 100);
        }
    } else if (g_applied) {
        gamesettings::WriteFov(g_gameScale, g_gameAuto);
        g_applied = false;
        g_loggedWant = 0;
        LOG("field of view: the game's own setting back (%.0f %%%s)", g_gameScale * 100, g_gameAuto ? ", AutoFOV on" : "");
    }
}

}  // namespace fov
