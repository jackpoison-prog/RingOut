// The in-game menu, driven the way a player drives it: keystrokes in, settings
// out. It had no automated coverage at all.
//
// Not because it is hard to test -- RecompMenu exposes Toggle/OnKey/OnEscape and
// the actions happen there, not in Draw() -- but because the obvious way in is
// through the window, and scripted input does not reach it: the determinism
// harness injects PAD input, while the menu is keyboard-driven, and xdotool
// cannot reach an XWayland surface KWin owns. So every route a test might take
// looked blocked, and the programmatic one went unnoticed.
//
// No ImGui context, no window, no core. Toggle() hands the pause to a worker
// that no-ops unless Core::IsRunning, and the row lists for the static tabs are
// compile-time constants, so navigation works with nothing booted.

#include "VideoCommon/RecompMenu.h"
#include "VideoCommon/RecompDisplayRefresh.h"

#include "Common/Config/Config.h"
#include "Core/Config/GraphicsSettings.h"
#include "Core/Config/MainSettings.h"
#include "Core/HW/SI/SI_Device.h"
#include "Core/RecompWidescreen.h"
#include "UICommon/UICommon.h"
#include "VideoCommon/VideoConfig.h"

#include <algorithm>
#include <atomic>
#include <chrono>
#include <thread>
#include <filesystem>
#include <string>
#include <vector>

namespace fs = std::filesystem;
using Key = RecompMenu::Key;

int main()
{
  const fs::path root = fs::temp_directory_path() / "moderngekko-menu-test";
  fs::remove_all(root);
  fs::create_directories(root);
  UICommon::SetUserDirectory(root.string());
  UICommon::Init();

  // Tabs are System, Video, Audio, Controls, Cheats, and Toggle() opens on
  // System with the tab selector (row 0) focused. Declaration order is the
  // on-screen order, so these counts are the same ones a player presses.
  constexpr int kSystemToVideo = 1;
  constexpr int kSystemToAudio = 2;
  constexpr int kSystemToControls = 3;

  if (RecompMenu::IsOpen())
    return 1;

  // Keys while CLOSED must do nothing. OnKey returns early on !open, and a
  // regression there would let a stray keypress reconfigure the game while
  // somebody is playing it.
  const bool widescreen_at_rest = Config::Get(Config::GFX_WIDESCREEN_HACK);
  RecompMenu::OnKey(Key::Down);
  RecompMenu::OnKey(Key::Right);
  RecompMenu::OnKey(Key::Activate);
  if (Config::Get(Config::GFX_WIDESCREEN_HACK) != widescreen_at_rest)
    return 2;

  // Open, close with Escape, open again.
  RecompMenu::Toggle();
  if (!RecompMenu::IsOpen())
    return 3;
  RecompMenu::OnEscape();
  if (RecompMenu::IsOpen())
    return 4;
  RecompMenu::Toggle();
  if (!RecompMenu::IsOpen())
    return 5;

  // VIDEO tab, first row: Widescreen.
  for (int i = 0; i < kSystemToVideo; ++i)
    RecompMenu::OnKey(Key::Right);
  RecompMenu::OnKey(Key::Down);
  RecompMenu::OnKey(Key::Right);

  if (Config::Get(Config::GFX_WIDESCREEN_HACK) == widescreen_at_rest)
    return 6;
  // The hack and the aspect mode are ALWAYS flipped together. The hack alone
  // widens the projection while the output stays 4:3; the aspect mode alone
  // stretches the image instead of widening the field of view. Either half on
  // its own is a visible bug, so the pairing is asserted, not assumed.
  if (Config::Get(Config::GFX_ASPECT_RATIO) != AspectMode::ForceWide)
    return 7;

  RecompMenu::OnKey(Key::Right);
  if (Config::Get(Config::GFX_WIDESCREEN_HACK) != widescreen_at_rest)
    return 8;
  if (Config::Get(Config::GFX_ASPECT_RATIO) != AspectMode::Auto)
    return 9;

  // VIDEO tab, second row: Screen shape. With no disc there is no constant
  // table, so the row must refuse -- and it must be the row under Widescreen,
  // not Internal Resolution (which a missing row would leave there).
  const int efb_before = Config::Get(Config::GFX_EFB_SCALE);
  const auto shape_before = RecompWidescreen::GetShape();
  RecompMenu::OnKey(Key::Down);
  RecompMenu::OnKey(Key::Right);
  if (Config::Get(Config::GFX_EFB_SCALE) != efb_before)
    return 17;
  if (RecompWidescreen::GetShape() != shape_before)
    return 18;

  // VIDEO tab, fourth row: Aspect Ratio. A screen shape shows as Dolphin's
  // Custom aspect; the row must treat that as the 16:9 step it replaces, so
  // Right goes to 4:3 -- not to 16:9, which is what reading Custom as "Auto"
  // did, and which the shape logic then silently reverted.
  Config::SetBase(Config::GFX_ASPECT_RATIO, AspectMode::Custom);
  Config::SetBase(Config::GFX_CUSTOM_ASPECT_RATIO_WIDTH, 64);
  Config::SetBase(Config::GFX_CUSTOM_ASPECT_RATIO_HEIGHT, 27);
  RecompMenu::OnKey(Key::Down);
  RecompMenu::OnKey(Key::Down);
  RecompMenu::OnKey(Key::Right);
  if (Config::Get(Config::GFX_ASPECT_RATIO) != AspectMode::ForceStandard)
    return 19;
  Config::SetBase(Config::GFX_ASPECT_RATIO, AspectMode::Auto);
  RecompMenu::OnKey(Key::Up);
  RecompMenu::OnKey(Key::Up);

  // AUDIO tab, second row: Muted. A different tab and a different settings
  // system, so this catches a navigation change that happens to leave the
  // video path working.
  RecompMenu::OnEscape();
  RecompMenu::Toggle();
  for (int i = 0; i < kSystemToAudio; ++i)
    RecompMenu::OnKey(Key::Right);
  const bool muted_before = Config::Get(Config::MAIN_AUDIO_MUTED);
  RecompMenu::OnKey(Key::Down);   // row 1: Volume
  RecompMenu::OnKey(Key::Down);   // row 2: Muted
  RecompMenu::OnKey(Key::Right);
  if (Config::Get(Config::MAIN_AUDIO_MUTED) == muted_before)
    return 10;

  // CONTROLS tab, third row: the Player 2 pad switch. Worth its own case
  // because it is the one row in that tab that is not a binding -- the two
  // above it drive the device picker and Space RESCANS there, so an off-by-one
  // in the header count would silently turn a port toggle into a device rescan
  // and the port would never move.
  RecompMenu::OnEscape();
  RecompMenu::Toggle();
  for (int i = 0; i < kSystemToControls; ++i)
    RecompMenu::OnKey(Key::Right);
  const auto& port2 = Config::GetInfoForSIDevice(1);
  // Default is a controller: this is a two-player fighting game and the
  // packages ship no Dolphin.ini for a player to have configured.
  if (Config::Get(port2) != SerialInterface::SIDEVICE_GC_CONTROLLER)
    return 13;
  RecompMenu::OnKey(Key::Down);   // row 1: Configure (which port)
  RecompMenu::OnKey(Key::Down);   // row 2: Input Backend
  RecompMenu::OnKey(Key::Down);   // row 3: Device
  RecompMenu::OnKey(Key::Down);   // row 4: Player 2 pad
  RecompMenu::OnKey(Key::Activate);
  if (Config::Get(port2) != SerialInterface::SIDEVICE_NONE)
    return 14;
  // Left/Right must move it too. Every other row in this menu changes with the
  // arrows, and a row that only answered to Space read as broken.
  RecompMenu::OnKey(Key::Right);
  if (Config::Get(port2) != SerialInterface::SIDEVICE_GC_CONTROLLER)
    return 15;

  // The port selector must not be reachable by the same keystrokes as the pad
  // switch: they sit three rows apart, and a header-count slip would put the
  // toggle where the selector is and silently stop the port ever changing.
  // Walking back up to row 1 and pressing Right switches the port being
  // configured, and must leave the ATTACHMENT alone.
  for (int i = 0; i < 3; ++i)
    RecompMenu::OnKey(Key::Up);
  RecompMenu::OnKey(Key::Right);
  if (Config::Get(port2) != SerialInterface::SIDEVICE_GC_CONTROLLER)
    return 16;

  // Escape backs out of the menu, and keys are inert again afterwards.
  RecompMenu::OnEscape();
  if (RecompMenu::IsOpen())
    return 11;
  const bool muted_after = Config::Get(Config::MAIN_AUDIO_MUTED);
  RecompMenu::OnKey(Key::Right);
  if (Config::Get(Config::MAIN_AUDIO_MUTED) != muted_after)
    return 12;

  // --- The in-game Video Settings page (RecompMenu::PageRows / ApplyPageRows, Video).
  // Its rows are the overlay's own settings; these pin the order, the Smooth Motion
  // filter, the index round trip and that a page only applies what the player changed.
  {
    std::vector<std::string> expected = {
        "Internal Resolution", "Anti-Aliasing", "Anisotropic Filter", "Texture Filtering",
        "V-Sync",              "Smooth Motion", "Screen Shape",       "Aspect Ratio",
        "Lens Flares",         "Filter",        "Texture Packs",      "Show FPS",
        "Fullscreen"};
    if (!RecompDisplayRefresh::SmoothMotionOffered())
      std::erase(expected, std::string("Smooth Motion"));
    auto rows = RecompMenu::PageRows(RecompMenu::SettingsPage::Video);
    std::vector<std::string> labels;
    for (const auto& row : rows)
      labels.push_back(row.label);
    if (labels != expected)  // VideoRowsMatchSpecOrder / VideoRowsOmitSmoothMotionWhenNotOffered
      return 20;
    for (const auto& row : rows)
      if (row.values.empty() || row.current < 0 ||
          row.current >= static_cast<int>(row.values.size()))
        return 21;

    const auto find = [&](const char* label) {
      return static_cast<int>(std::find(labels.begin(), labels.end(), label) - labels.begin());
    };
    const int aa = find("Anti-Aliasing"), res = find("Internal Resolution"),
              vsync = find("V-Sync");

    // SetItemIndexRoundTrips: through the page's own apply path.
    std::vector<int> opened;
    for (const auto& row : rows)
      opened.push_back(row.current);
    std::vector<int> closed = opened;
    closed[aa] = 2;
    closed[res] = 2;
    RecompMenu::ApplyPageRows(RecompMenu::SettingsPage::Video, opened, closed);
    if (Config::Get(Config::GFX_MSAA) != 4u || Config::Get(Config::GFX_EFB_SCALE) != 3)
      return 22;
    rows = RecompMenu::PageRows(RecompMenu::SettingsPage::Video);
    if (rows[aa].current != 2 || rows[res].current != 2 || rows[aa].values[2] != "4x MSAA")
      return 23;

    // ExitAppliesOnlyRowsThePlayerChanged: the overlay changes V-Sync while the page is
    // open; leaving the page after changing only Anti-Aliasing must keep it.
    opened.clear();
    for (const auto& row : rows)
      opened.push_back(row.current);
    const bool vsync_before = Config::Get(Config::GFX_VSYNC);
    Config::SetBase(Config::GFX_VSYNC, !vsync_before);
    closed = opened;
    closed[aa] = 1;
    RecompMenu::ApplyPageRows(RecompMenu::SettingsPage::Video, opened, closed);
    if (Config::Get(Config::GFX_VSYNC) == vsync_before || Config::Get(Config::GFX_MSAA) != 2u)
      return 24;
    if (vsync >= static_cast<int>(rows.size()))
      return 25;
  }

  // --- The in-game Audio Settings page (SettingsPage::Audio): the overlay's AUDIO rows.
  {
    using RecompMenu::SettingsPage;
    auto rows = RecompMenu::PageRows(SettingsPage::Audio);
    std::vector<std::string> labels;
    for (const auto& row : rows)
      labels.push_back(row.label);
    // AudioRowsMatchSpec
    if (labels != std::vector<std::string>{"Volume", "Mute", "Audio Latency", "Fill Audio Gaps"})
      return 30;
    if (rows[0].values.size() != 21 || rows[1].values.size() != 2 || rows[2].values.size() != 41 ||
        rows[3].values.size() != 2)
      return 31;
    if (rows[0].values[20] != "100" || rows[0].values[0] != "0" || rows[2].values[40] != "200 ms" ||
        rows[2].values[0] != "0 ms" || rows[1].values[1] != "ON" || rows[3].values[0] != "OFF")
      return 32;

    // AudioRowsRoundTrip: every index of every row, through the page's apply path; the row's
    // current index and value name follow.
    for (int r = 0; r < 4; ++r)
    {
      for (int i = 0; i < static_cast<int>(rows[r].values.size()); ++i)
      {
        std::vector<int> opened;
        for (const auto& row : RecompMenu::PageRows(SettingsPage::Audio))
          opened.push_back(row.current);
        std::vector<int> closed = opened;
        closed[r] = i;
        RecompMenu::ApplyPageRows(SettingsPage::Audio, opened, closed);
        const auto after = RecompMenu::PageRows(SettingsPage::Audio);
        if (after[r].current != i)
          return 33;
      }
    }
    Config::SetBase(Config::MAIN_AUDIO_VOLUME, 35);
    if (RecompMenu::PageRows(SettingsPage::Audio)[0].current != 7)
      return 34;

    // AudioOffGridValueKeptWhenRowUntouched: hand-edited values off the 5-step grid show the
    // step below and survive a page that changed another row.
    Config::SetBase(Config::MAIN_AUDIO_LATENCY, 32);
    Config::SetBase(Config::MAIN_AUDIO_VOLUME, 47);
    rows = RecompMenu::PageRows(SettingsPage::Audio);
    if (rows[2].current != 6 || rows[0].current != 9)
      return 35;
    const bool muted = Config::Get(Config::MAIN_AUDIO_MUTED);
    std::vector<int> opened;
    for (const auto& row : rows)
      opened.push_back(row.current);
    std::vector<int> closed = opened;
    closed[1] = muted ? 0 : 1;
    RecompMenu::ApplyPageRows(SettingsPage::Audio, opened, closed);
    if (Config::Get(Config::MAIN_AUDIO_LATENCY) != 32 || Config::Get(Config::MAIN_AUDIO_VOLUME) != 47 ||
        Config::Get(Config::MAIN_AUDIO_MUTED) == muted)
      return 36;
    // AudioOffGridEditLandsOnShownValue: picking a value on the page gives exactly that value,
    // even from off the grid (47 -> "0" is silence, not 2; 32 -> "35 ms" is 35).
    opened.clear();
    for (const auto& row : RecompMenu::PageRows(SettingsPage::Audio))
      opened.push_back(row.current);
    closed = opened;
    closed[0] = 0;
    closed[2] = 7;
    RecompMenu::ApplyPageRows(SettingsPage::Audio, opened, closed);
    if (Config::Get(Config::MAIN_AUDIO_VOLUME) != 0 || Config::Get(Config::MAIN_AUDIO_LATENCY) != 35)
      return 37;
  }

  // QueueQuitCallsQuitOnce: the game's QUIT GAME (CPU thread) asks; the host's next tick quits
  // through the overlay's Quit path, once (Auto-Resume off here).
  {
    static std::atomic<int> quits{0};
    RecompMenu::SetQuitCallback([] { ++quits; });
    RecompMenu::QueueQuit();
    RecompMenu::HostTick();
    RecompMenu::HostTick();
    for (int i = 0; i < 600 && quits.load() == 0; ++i)
      std::this_thread::sleep_for(std::chrono::milliseconds(10));
    std::this_thread::sleep_for(std::chrono::milliseconds(200));
    RecompMenu::SetQuitCallback(nullptr);
    if (quits.load() != 1)
      return 38;
  }

  UICommon::Shutdown();
  fs::remove_all(root);
  return 0;
}
