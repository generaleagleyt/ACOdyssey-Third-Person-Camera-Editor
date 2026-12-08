#pragma once
// The game's camera positions, changed in memory while the game runs.
//
// The game keeps where the camera sits behind the player as data: "IdealOffsetData" objects, each holding 12
// positions (sideways, back, up; one per camera angle) for one situation (standing, running, fighting, swimming...).
// Changing those numbers moves the camera at once (ACO Research 1.1.1, 2026-12-05). This module finds every such
// object by its class (vtable), keeps the numbers the game loaded, and writes the chosen look on top of them.
// It only ever writes to objects of that class (never to memory that merely holds similar numbers).
#include <cstdint>
#include <string>

namespace camera {

// Situations a preset can set apart from its general look. Each is one ini section ([Walking]...) and one table in
// the Mod Menu; which camera objects belong to each is the kSituationObjects table in camera.cpp.
enum Situation : int { Walking, Running, Sneaking, Swimming, Diving, Horse, Boat, Aiming, Arrow, kSituations };
// The situation's ini section name ("Walking").
const wchar_t* SituationName(int situation);

// A preset's change in one situation, on top of its general look (all 0 = the same as the general look).
struct Change {
    float distance = 0.0f;     // added to the preset's Distance
    float side = 0.0f;         // added to the preset's Side
    float height = 0.0f;       // added to the preset's Height
    bool likeRunning = false;  // Walking only: start from the running camera's positions (no walking zoom-in)
    bool operator==(const Change&) const = default;
};

// One preset's change to every camera position.
struct Look {
    float distance = 1.0f;  // times the base position (1 = unchanged; all three numbers are scaled, toward the player)
    float side = 0.0f;      // metres added sideways
    float height = 0.0f;    // metres added upwards
    bool vanilla = false;   // start from the original game's positions even if a camera mod (Ascension...) is installed
    Change situation[kSituations];  // per situation, on top of the numbers above
    bool operator==(const Look&) const = default;
};

// Finds the camera data class and starts the background worker. False = not found: the mod does nothing (logged).
bool Install();
// The look to show (any thread). The worker applies it within a moment; the first time it has to search memory,
// which takes a few seconds.
void Set(const Look& look);
// A loading screen ended: the game may have loaded new camera data, so the worker searches again.
void LoadingEnded();
// While a look other than the game's is on, search again this often (0 = only after loading screens).
void SetSearchEvery(float seconds);
// True while the worker searches memory (for a "please wait" on screen).
bool Searching();
// Camera data objects found by the last search (0 = none yet).
int Found();
// The numbers the game loaded into a camera data object this mod manages (36 floats), whatever look is on now.
// False = not one of ours (not found yet, or no look was ever on: then the object holds the game's own numbers).
bool GameNumbers(uintptr_t object, float* out);

}  // namespace camera
