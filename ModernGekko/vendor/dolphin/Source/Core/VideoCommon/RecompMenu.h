// Copyright 2026 ModernGekko Project
// SPDX-License-Identifier: GPL-2.0-or-later

// In-game settings overlay for the static-recompilation runtime, in the style of
// other console recompilation projects: Escape opens a pause menu that exposes
// the settings a player actually wants mid-session (widescreen, internal
// resolution, volume, save states) without dropping to a config file.
//
// Threading: OnKey/Toggle are called from the host (platform) thread, Draw from
// the video thread inside OnScreenUI::Finalize. All state is behind a mutex.

#pragma once

#include <functional>
#include <string>
#include <vector>

// ImGui's own type, declared here so this header does not pull in imgui.h.
struct ImFont;

namespace RecompMenu
{
enum class Key
{
  Up,
  Down,
  Left,
  Right,
  Activate,
  // Delete key, or X on a pad. Only the SHOTS grid listens for it, and only as
  // the second half of an arm-then-confirm pair.
  Delete,
};

bool IsOpen();

// Opens/closes the overlay. Pauses and resumes emulation as a side effect --
// with the core paused the video thread stops presenting, so while the menu is
// open the host loop must call PumpFrame() to keep it drawn and responsive.
void Toggle();

void OnKey(Key key);

// Escape: cancels an in-progress input detection, else backs out of a subpage,
// else closes the menu.
void OnEscape();

// Builds the ImGui window. Called from OnScreenUI::Finalize with the ImGui lock
// held; does nothing when closed.
void Draw();

// Called once per host-loop iteration, menu open or not. Currently only drives
// the RECOMP_MENU_AUTOOPEN debug aid.
void HostTick();

// Frees the menu's backend textures. Called from OnScreenUI's destructor, on
// the video thread, while the graphics API is still alive.
void ReleaseGraphics();

// The heavier instance of the OSD font, built alongside the normal one by
// OnScreenUI. Null until then, and null again once the atlas is torn down --
// the menu falls back to the normal weight rather than dereferencing it.
void SetBoldFont(ImFont* font);

// Forces a redraw while emulation is paused. Safe only while the menu is open
// (the video thread is idle then). No-op otherwise.
void PumpFrame();

// Actions the menu cannot perform itself -- supplied by the platform layer.
void SetFullscreenCallback(std::function<void()> callback);
void SetQuitCallback(std::function<void()> callback);

// Hold-to-fast-forward. true overrides MAIN_EMULATION_SPEED with 0 (unlimited)
// in the session layer; false removes the override so the configured speed is
// back in charge. Idempotent, callable from the host thread.
void SetFastForward(bool enable);

// Auto-resume, load half: if the feature is on and a save exists, waits (on a
// worker) for the core to reach Running and loads it. Call once after a
// successful boot. The save half lives in the menu's Quit action.
void ScheduleAutoResumeLoad();

// The file this session is recording to or playing back, so the REPLAYS tab can
// name it. The movie system knows the mode but never the filename.
void SetActiveReplay(std::string name);

// The in-game settings pages (the game's own Options menu and fight pause,
// RecompOptionsMenu): Video Settings shows this menu's VIDEO settings, Audio Settings its AUDIO
// ones, so the two always agree. `values` are every value the row can take, in step order;
// `current` indexes them.
enum class SettingsPage
{
  Video,
  Audio,
};
struct PageRow
{
  std::string label;
  std::vector<std::string> values;
  std::string help;
  int current = 0;
};
std::vector<PageRow> PageRows(SettingsPage page);

// Applies a page the player has left: only rows whose index differs between `opened` and
// `closed` are changed (stepped through the same code as this menu's arrows), so a value
// changed here while the page was open is kept. Saves the config. True if anything changed.
bool ApplyPageRows(SettingsPage page, const std::vector<int>& opened,
                   const std::vector<int>& closed);

// For the CPU thread (the page closes inside the game's code): ApplyPageRows runs at the next
// HostTick, on the host thread, because Video may switch fullscreen.
void QueuePageApply(SettingsPage page, std::vector<int> opened, std::vector<int> closed);
// The game's QUIT GAME was confirmed (CPU thread); the next HostTick quits the way the menu's
// Quit Game row does (Auto-Resume save first when enabled). Once per process.
void QueueQuit();
// The game's own Screen Ratio page: the 4:3 lock, and the player's choice when they leave
// it, adopted into RingOut's widescreen setting on the host thread.
bool GameScreenRatioLocked();
void QueueGameScreenRatio(bool wide);
}  // namespace RecompMenu
