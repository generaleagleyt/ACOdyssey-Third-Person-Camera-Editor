#pragma once
// Preset files: every preset is also one small file, plugins\ThirdPersonCameraEditor\Presets\<preset name>.ini, so players can share
// a preset (upload the file) and add one (drop a file in, also while the game runs).
//
// The folder is the preset list. ThirdPersonCameraEditor.ini's [Presets] and situation sections stay the working copy the game and
// the ACO Mod Menu use, and this module keeps the two in step:
//   - a file that is new, or changed on disk since this module last saw it, wins: its preset is added to the end of
//     [Presets] or replaces the ini's lines;
//   - otherwise the ini wins: a preset changed in the Mod Menu is written to its file at once;
//   - a file deleted = the preset removed; a file renamed (same contents) = the preset renamed in its place;
//   - a preset in the ini with no file that never had one (a line added by hand, a default put back by "Restore
//     defaults") gets a file.
// "Had a file" is remembered across game starts in plugins\ThirdPersonCameraEditor\PresetFiles.txt. When the Presets folder does
// not exist (first start, or the player deleted it), it is made and filled from the ini.
#include <string>
#include <utility>
#include <vector>

namespace presetfiles {

// pluginDir ends with a backslash; ini = ThirdPersonCameraEditor.ini's full path. Call once at start, before the first Sync.
void Init(const std::wstring& pluginDir, const std::wstring& ini);

struct Result {
    bool iniChanged = false;                                    // re-read the settings
    std::vector<std::pair<std::wstring, std::wstring>> renamed;  // (old name, new name)
};
// Brings the folder and the ini in step. menuOpen = the Mod Menu is showing the ini: then only files are written
// (presets changed in the menu); additions, removals and renames wait until it closes.
Result Sync(bool menuOpen);
// Cheap check for the polling loop: a file in the folder was added, changed or deleted since the last Sync.
bool FolderChanged();
// The folder, for the log and messages.
const std::wstring& Folder();

// For the Mod Menu's buttons (the menu re-reads the ini right after them, so changing it while open is fine):
// a name that can be both a preset name and a file name.
bool UsableName(const std::wstring& name);
// Adds preset `to` at the end of [Presets] as a copy of `from` (its line and its situation lines). The next Sync
// writes its file. False = no preset `from`.
bool CopyInIni(const std::wstring& from, const std::wstring& to);
// Removes a preset: its lines in the ini and its file. False = the file could not be deleted (logged).
bool Remove(const std::wstring& name);

}  // namespace presetfiles
