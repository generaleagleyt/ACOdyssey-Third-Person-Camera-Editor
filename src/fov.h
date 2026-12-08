#pragma once
// The field of view: Third Person Camera Editor's own setting in place of the game's FOVScale (the options slider stops at 115 %).
// It is written into the game's settings object in memory (kit module gamesettings), so the game applies it exactly
// as its own setting; ACOdyssey.ini is never touched by this mod. Ours always wins: when the game's value changes
// (the player moved the slider, or the game made a new settings object), it is remembered as the game's own and ours
// is written again. AutoFOV is held off meanwhile. Turning ours off (0, or the mod off) gives back the game's values.
//
// True First Person Camera reads the same value from memory to keep its own first-person field of view right, so
// nothing changes here in first person.

namespace fov {

// Call every frame (render thread). want > 0: hold the game's FOVScale at want; 0 = the game's own setting.
void Update(float want);

}  // namespace fov
