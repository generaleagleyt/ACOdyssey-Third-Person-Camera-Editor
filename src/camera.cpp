#include "camera.h"

#include <windows.h>

#include <algorithm>
#include <array>
#include <atomic>
#include <cstdio>
#include <cstdint>
#include <cstring>
#include <mutex>
#include <string>
#include <vector>

#include "camdata.h"
#include "camrecords.h"
#include "log.h"

namespace camera {
namespace {

using camdata::kFloats;

// ---- Tuning ----
constexpr DWORD kTickMs = 250;                     // the worker looks for work this often
constexpr ULONGLONG kVerifyMs = 2000;              // ...and checks the objects it changed this often
constexpr ULONGLONG kSearchAfterLoadingMs = 1500;  // after a loading screen, wait this long, then search again
constexpr int kLogNewObjects = 24;                 // a repeat search logs this many objects it had not seen before

// The situations' ini section names (camera.h Situation order).
constexpr const wchar_t* kSituationNames[kSituations] = {L"Walking", L"Running", L"Sneaking", L"Swimming", L"Diving", L"Horse", L"Boat",
                                                                  L"Aiming", L"Arrow"};

// Which camera objects each situation is: the record the game reads in it (ACO Research "camera in use", reference
// doc 6b "Situation map"), and the place in the record (-1 = every object of the record). Objects in no line keep
// the preset's general look.
struct SituationObjects {
    Situation situation;
    const char* record;
    int array;
};
constexpr SituationObjects kSituationObjects[] = {
    {Walking, "WalkIdle", -1},          // walking reads only WalkIdle#0 (standing still mixes it with running)
    {Running, "ACD_Ground", 12},        // running
    {Sneaking, "ACD_Ground", 11},       // sneaking, still or moving
    {Swimming, "Swim", -1},             // swimming reads Swim#0 + #3
    {Diving, "Underwater", -1},         // diving reads Underwater#0 + #2
    {Horse, "ACE Camera Root", 202},    // riding: the mount cameras sit in the root record
    {Horse, "ACE Camera Root", 126},    // standing still on the horse
    {Boat, "Felucca", -1},              // steering the small boat
    {Aiming, "Aiming", -1},             // aiming a bow: #0 aimed, #8 arrow drawn (the rest of the record follows)
    {Arrow, "ACE Camera Root", 50},     // the Hunter arrow ability: the camera follows the arrow
};
// "like running" (Walking) starts from this object's positions.
constexpr const char* kRunningRecord = "ACD_Ground";
constexpr int kRunningArray = 12;

struct Obj {
    uintptr_t addr;
    float orig[kFloats];     // what the game loaded
    float base[kFloats];     // what a "vanilla" look starts from (orig, or the vanilla numbers a camera mod replaced)
    float written[kFloats];  // what we wrote last
    bool mapped;             // base differs from orig (a camera mod's numbers, put back to vanilla)
    camrecords::Label label; // which camera situation (record) and place it is (camrecords.h)
    int situation = -1;      // Situation, or -1 = none of them (the preset's general look)
    bool running = false;    // the running camera object ("like running" starts from its positions)
};

HANDLE g_wake = nullptr;
std::mutex g_mx;
Look g_want;                // under g_mx
bool g_wantSet = false;     // under g_mx
ULONGLONG g_rescanAt = 0;   // under g_mx; 0 = none asked for
std::atomic<unsigned> g_searchEveryMs{0};  // repeat the search this often while a look is on (0 = only after loading)
std::atomic<bool> g_searching{false};
std::atomic<int> g_found{0};
std::vector<Obj> g_objs;  // worker thread only

// The game's own numbers of every object, for other plugins (GameNumbers; ACO Research names objects by them).
std::mutex g_pubMx;
std::vector<std::pair<uintptr_t, std::array<float, kFloats>>> g_pub;  // under g_pubMx, sorted by address

void Publish() {
    std::vector<std::pair<uintptr_t, std::array<float, kFloats>>> pub;
    pub.reserve(g_objs.size());
    for (const Obj& o : g_objs) {
        std::array<float, kFloats> a;
        memcpy(a.data(), o.orig, sizeof o.orig);
        pub.push_back({o.addr, a});
    }
    std::sort(pub.begin(), pub.end(), [](const auto& a, const auto& b) { return a.first < b.first; });
    std::lock_guard<std::mutex> lock(g_pubMx);
    g_pub.swap(pub);
}

// The vanilla numbers for an object's place: by its label, else by its numbers alone (where that is unambiguous).
void SetBase(Obj& o) {
    const float* v = camrecords::VanillaAt(o.label, o.orig);
    if (!v) v = camrecords::VanillaByContent(o.orig);
    memcpy(o.base, v ? v : o.orig, sizeof o.base);
    o.mapped = v && memcmp(v, o.orig, sizeof o.orig) != 0;
}

// The game loaded (or replaced) an object's numbers.
void SetOrig(Obj& o, const float* now) {
    memcpy(o.orig, now, sizeof o.orig);
    memcpy(o.written, now, sizeof o.written);
    SetBase(o);
}

// The situation of a labelled object (-1 = none), from kSituationObjects.
int SituationOf(const camrecords::Label& label) {
    if (!label.Known()) return -1;
    const char* record = camrecords::RecordName(label.record);
    for (const SituationObjects& s : kSituationObjects)
        if (strcmp(s.record, record) == 0 && (s.array < 0 || s.array == label.array)) return s.situation;
    return -1;
}

// Labels every object with its camera situation from the game's numbers (orig), and sets the vanilla numbers.
void Label() {
    std::sort(g_objs.begin(), g_objs.end(), [](const Obj& a, const Obj& b) { return a.addr < b.addr; });
    std::vector<const float*> nums;
    nums.reserve(g_objs.size());
    for (const Obj& o : g_objs) nums.push_back(o.orig);
    camrecords::Summary s;
    const std::vector<camrecords::Label> labels = camrecords::Identify(nums, &s);
    size_t mapped = 0;
    for (size_t i = 0; i < g_objs.size(); ++i) {
        Obj& o = g_objs[i];
        o.label = labels[i];
        o.situation = SituationOf(o.label);
        o.running = o.label.Known() && strcmp(camrecords::RecordName(o.label.record), kRunningRecord) == 0 && o.label.array == kRunningArray;
        SetBase(o);
        if (o.mapped) ++mapped;
    }
    std::string variants;
    for (int v = 0; v < camrecords::Variants(); ++v)
        if (s.perVariant[v]) variants += std::string(variants.empty() ? "" : ", ") + camrecords::VariantName(v) + " " + std::to_string(s.perVariant[v]);
    LOG("camera: %d of %d object(s) identified in %d camera situation(s) in %.0f ms (numbers as in: %s); %zu with a camera "
        "mod's numbers that have vanilla ones",
        s.labelled, s.objects, s.records, s.ms, variants.empty() ? "-" : variants.c_str(), mapped);
    int per[kSituations] = {};
    for (const Obj& o : g_objs)
        if (o.situation >= 0) ++per[o.situation];
    std::string list;
    for (int i = 0; i < kSituations; ++i) {
        char item[48];
        std::snprintf(item, sizeof item, "%s%ls %d", i ? ", " : "", kSituationNames[i], per[i]);
        list += item;
    }
    LOG("camera: objects per situation: %s (the rest use the preset's general look)", list.c_str());
}

// Searches all of the game's writable memory for camera data objects.
void Scan() {
    g_searching = true;
    camdata::ScanStats st;
    const std::vector<uintptr_t> found = camdata::FindObjects(&st);
    std::vector<Obj> fresh;
    const bool repeat = !g_objs.empty();
    int newLogged = 0;
    size_t kept = 0;
    float now[kFloats];
    for (uintptr_t addr : found) {
        if (!camdata::Read(addr, now)) continue;
        Obj o{};
        o.addr = addr;
        // An object found before that still holds what we wrote keeps the game's numbers we stored.
        bool known = false;
        for (const Obj& old : g_objs)
            if (old.addr == addr && memcmp(old.written, now, sizeof now) == 0) {
                o = old;
                known = true;
                ++kept;
                break;
            }
        if (!known) {
            SetOrig(o, now);
            bool seen = false;  // at the same place before, with other numbers (the game replaced them)
            for (const Obj& old : g_objs) seen |= old.addr == addr;
            if (repeat && newLogged < kLogNewObjects) {
                ++newLogged;
                LOG("camera:   %s object %p: (%.3g %.3g %.3g) (%.3g %.3g %.3g) (%.3g %.3g %.3g)", seen ? "renewed" : "new",
                    reinterpret_cast<void*>(addr), now[0], now[1], now[2], now[12], now[13], now[14], now[24], now[25], now[26]);
            }
        }
        fresh.push_back(o);
    }
    // Objects the search missed but that still hold what we wrote stay (a page can be briefly unreadable to the
    // search, e.g. while ACO Research watches it). Dropping them would later take our numbers for the game's own
    // and apply the look twice.
    size_t missed = 0;
    for (const Obj& old : g_objs) {
        if (std::binary_search(found.begin(), found.end(), old.addr)) continue;
        if (!camdata::Read(old.addr, now) || memcmp(now, old.written, sizeof now) != 0) continue;
        fresh.push_back(old);
        ++kept;
        ++missed;
    }
    if (missed) LOG("camera: %zu object(s) the search did not see still hold our numbers; kept", missed);
    g_objs.swap(fresh);
    LOG("camera: search took %.1f s over %.1f GB in %d regions: %zu object(s) (%zu kept from the last search, %zu new or renewed); "
        "%zu vtable match(es) skipped: %zu other header, %zu odd numbers",
        st.seconds, st.gigabytes, st.regions, g_objs.size(), kept, g_objs.size() - kept, st.badHeader + st.badNumbers,
        st.badHeader, st.badNumbers);
    Label();
    Publish();
    g_found = static_cast<int>(g_objs.size());
    g_searching = false;
}

// Drops objects that are gone; takes new game numbers where the game replaced ours. True = something to re-apply.
bool Verify() {
    size_t gone = 0, replaced = 0;
    float now[kFloats];
    for (size_t i = 0; i < g_objs.size();) {
        Obj& o = g_objs[i];
        if (!camdata::Read(o.addr, now)) {
            o = g_objs.back();
            g_objs.pop_back();
            ++gone;
            continue;
        }
        if (memcmp(now, o.written, sizeof now) != 0) {
            SetOrig(o, now);
            ++replaced;
        }
        ++i;
    }
    if (gone || replaced) {
        LOG("camera: %zu object(s) gone, %zu with new numbers from the game; %zu left", gone, replaced, g_objs.size());
        g_found = static_cast<int>(g_objs.size());
        Publish();
    }
    return replaced > 0;
}

void Apply(const Look& look) {
    size_t written = 0, failed = 0, fromVanilla = 0, likeRunning = 0, perSituation = 0;
    const Obj* running = nullptr;
    for (const Obj& o : g_objs)
        if (o.running) {
            running = &o;
            break;
        }
    float out[kFloats];
    for (Obj& o : g_objs) {
        const float* from = look.vanilla ? o.base : o.orig;
        if (look.vanilla && o.mapped) ++fromVanilla;
        // The preset's general look, plus its change for this object's situation.
        float distance = look.distance, side = look.side, height = look.height;
        if (o.situation >= 0) {
            const Change& c = look.situation[o.situation];
            if (!(c == Change{})) ++perSituation;
            distance += c.distance;
            side += c.side;
            height += c.height;
            if (c.likeRunning && running && &o != running) {
                from = look.vanilla ? running->base : running->orig;
                ++likeRunning;
            }
        }
        if (distance < 0) distance = 0;
        for (int p = 0; p < 12; ++p) {
            out[p * 3 + 0] = from[p * 3 + 0] * distance + side;
            out[p * 3 + 1] = from[p * 3 + 1] * distance;
            out[p * 3 + 2] = from[p * 3 + 2] * distance + height;
        }
        if (memcmp(out, o.written, sizeof out) == 0) continue;
        // Written only if still a camera data object right before (never to memory the game gave to something else).
        if (!camdata::Write(o.addr, out)) {
            ++failed;
            continue;
        }
        memcpy(o.written, out, sizeof out);
        ++written;
    }
    LOG("camera: look distance x%.2f, side %+.2f m, height %+.2f m%s: %zu object(s) written (%zu from vanilla numbers), %zu failed",
        look.distance, look.side, look.height, look.vanilla ? ", vanilla" : "", written, fromVanilla, failed);
    for (int i = 0; i < kSituations; ++i) {
        const Change& c = look.situation[i];
        if (c == Change{}) continue;
        LOG("camera:   %ls: distance %+.2f, side %+.2f m, height %+.2f m%s", kSituationNames[i], c.distance, c.side, c.height,
            c.likeRunning ? (running ? ", like running" : ", like running (no running camera found: its own)") : "");
    }
    if (perSituation || likeRunning) LOG("camera:   %zu object(s) with a situation's change, %zu like running", perSituation, likeRunning);
}

DWORD WINAPI Worker(LPVOID) {
    Look applied;
    bool appliedOnce = false, scanned = false;
    ULONGLONG lastVerify = 0, lastScan = 0;
    for (;;) {
        WaitForSingleObject(g_wake, kTickMs);
        const ULONGLONG now = GetTickCount64();
        Look want;
        bool haveWant, rescan;
        {
            std::lock_guard<std::mutex> lock(g_mx);
            want = g_want;
            haveWant = g_wantSet;
            rescan = g_rescanAt && now >= g_rescanAt;
            if (rescan) g_rescanAt = 0;
        }
        if (!haveWant) continue;
        const bool identity = want == Look{};
        bool dirty = false;
        // Search when there is something to change: the first time a look isn't the game's own, after each loading
        // screen once anything was found or changed, and every SearchEverySeconds while a look is on.
        const unsigned every = g_searchEveryMs;
        const bool due = scanned && !identity && every && now - lastScan >= every;
        if ((!scanned && !identity) || (rescan && (scanned || !identity)) || due) {
            Scan();
            scanned = true;
            dirty = true;
            lastScan = GetTickCount64();
        }
        if (!scanned) continue;
        if (now - lastVerify >= kVerifyMs) {
            dirty |= Verify();
            lastVerify = now;
        }
        if (dirty || !appliedOnce || !(want == applied)) {
            Apply(want);
            applied = want;
            appliedOnce = true;
        }
    }
}

}  // namespace

const wchar_t* SituationName(int situation) {
    return situation >= 0 && situation < kSituations ? kSituationNames[situation] : L"?";
}

bool Install() {
    if (!camdata::Vtable()) {
        LOG("camera: the camera data class was not found; the mod does nothing");
        return false;
    }
    g_wake = CreateEventW(nullptr, FALSE, FALSE, nullptr);
    HANDLE t = CreateThread(nullptr, 0, Worker, nullptr, 0, nullptr);
    if (!t) {
        LOG("camera: could not start the worker thread; the mod does nothing");
        return false;
    }
    CloseHandle(t);
    return true;
}

void Set(const Look& look) {
    {
        std::lock_guard<std::mutex> lock(g_mx);
        g_want = look;
        g_wantSet = true;
    }
    if (g_wake) SetEvent(g_wake);
}

void LoadingEnded() {
    {
        std::lock_guard<std::mutex> lock(g_mx);
        g_rescanAt = GetTickCount64() + kSearchAfterLoadingMs;
    }
    if (g_wake) SetEvent(g_wake);
}

void SetSearchEvery(float seconds) { g_searchEveryMs = seconds > 0 ? static_cast<unsigned>(seconds * 1000) : 0; }

bool Searching() { return g_searching; }
int Found() { return g_found; }

bool GameNumbers(uintptr_t object, float* out) {
    std::lock_guard<std::mutex> lock(g_pubMx);
    const auto it = std::lower_bound(g_pub.begin(), g_pub.end(), object, [](const auto& e, uintptr_t a) { return e.first < a; });
    if (it == g_pub.end() || it->first != object) return false;
    memcpy(out, it->second.data(), sizeof(float) * kFloats);
    return true;
}

}  // namespace camera
