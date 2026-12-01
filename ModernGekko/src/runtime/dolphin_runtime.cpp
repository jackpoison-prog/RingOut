#include "moderngekko/runtime.hpp"

#include "AudioCommon/AudioCommon.h"
#include "Common/Config/Config.h"
#include "Common/HookableEvent.h"
#include "VideoCommon/VideoBackendBase.h"

#include "Common/MsgHandler.h"
#include "Core/Boot/Boot.h"
#include "Core/Boot/BootManager.h"
#include "Core/HW/SI/SI_Device.h"
#include "Core/Movie.h"
#include "Core/Config/GraphicsSettings.h"
#include "Core/Config/MainSettings.h"
#include "Core/Config/StaticRecompSettings.h"
#include "Core/Core.h"
#include "Core/HW/GBACore.h"
#include "Core/HW/GCPad.h"
#include "Core/Host.h"
#include "Core/NetPlay/NetPlayClient.h"
#include "Core/PowerPC/JitInterface.h"
#include "Core/PowerPC/PowerPC.h"
#include "Core/PowerPC/StaticRecomp/StaticRecompCore.h"
#include "Core/PowerPC/StaticRecomp/StaticRecompModuleSource.h"
#include "VideoCommon/OnScreenDisplay.h"
#include "Core/RecompDeterminism.h"
#include "Core/System.h"
#include "DolphinNoGUI/Platform.h"
#include "InputCommon/ControllerEmu/ControllerEmu.h"
#include "InputCommon/ControllerInterface/ControllerInterface.h"
#include "InputCommon/InputConfig.h"
#include "UICommon/UICommon.h"
#include "VideoCommon/PerformanceMetrics.h"
#include "VideoCommon/RecompGameData.h"
#include "Core/RecompGuest.h"
#include "VideoCommon/RecompMenu.h"
#include "VideoCommon/VideoConfig.h"
#include "dolphin_runtime_internal.hpp"
#include "deck_native_pad.hpp"
#include "moderngekko/cpu_state.h"
#include "moderngekko/module_loader.hpp"

#include <algorithm>
#include <atomic>
#include <chrono>
#include <cmath>
#include <cstddef>
#include <cstdio>
#include <cstdlib>
#include <filesystem>
#include <fstream>
#include <fmt/format.h>
#include <mutex>
#include <ranges>
#include <thread>
#include <functional>
#include <sstream>
#include <string_view>
#include <unordered_map>
#include <utility>

#ifndef _WIN32
#include <unistd.h>   // fps watch: sysconf(_SC_CLK_TCK)
#endif
#ifdef _WIN32
#include <windows.h>  // LoadLibraryW: probing vulkan-1.dll before honouring a Vulkan pick
#include <tlhelp32.h> // fps watch: per-thread CPU times
// Types only (VK_NO_PROTOTYPES): the probe below resolves everything through
// vkGetInstanceProcAddr, so nothing links against the loader.
#define VK_NO_PROTOTYPES
#include <vulkan/vulkan_core.h>
#endif

#ifndef MODERNGEKKO_PROJECT_NAME
#define MODERNGEKKO_PROJECT_NAME "Ring Out"
#endif
#ifndef MODERNGEKKO_PROJECT_VERSION
#define MODERNGEKKO_PROJECT_VERSION "Ver 1.0"
#endif

// Process-wide state shared between the Host_* callbacks Dolphin calls from its
// own threads and the single live Runtime. s_runtime_mutex guards creation and
// teardown; the title fields are only written while it is held.
namespace {
static_assert(sizeof(ModernGekkoModuleDesc) == sizeof(StaticRecompModuleDesc));
static_assert(offsetof(ModernGekkoModuleDesc, chunk_hashes) ==
              offsetof(StaticRecompModuleDesc, chunk_hashes));

std::mutex s_runtime_mutex;
bool s_runtime_active = false;
Platform *s_platform = nullptr;
std::string s_window_title;
bool s_show_fps_in_title = true;
bool s_external_ui_common = false;
std::unique_ptr<BootSessionData> s_boot_session_data;

// Net-wait telemetry decoration removed: NetPlay::InputWaitTelemetry /
// GetInputWaitTelemetry live only in an unpushed RecompCore fork. The title is
// "<title> | <renderer> | <fps> FPS", in netplay as well as single player.
std::string FormatWindowTitle(const std::string &title, double fps) {
  if (!std::isfinite(fps) || fps < 0.0)
    fps = 0.0;
  return fmt::format("{} | {:.1f} FPS", title, fps);
}
} // namespace

std::vector<std::string> Host_GetPreferredLocales() { return {}; }
void Host_PPCSymbolsChanged() {}
void Host_PPCBreakpointsChanged() {}
bool Host_UIBlocksControllerState() { return false; }
void Host_Message(HostMessageID id) {
  if (id == HostMessageID::WMUserStop && s_platform)
    s_platform->Stop();
}
void Host_UpdateTitle(const std::string &) {
  if (!s_platform)
    return;

  auto &perf = Core::System::GetInstance().GetPerfMetrics();
  static const bool s_log_speed = std::getenv("STATICRECOMP_SPEED") != nullptr;
  if (s_log_speed)
    std::fprintf(stderr, "[perf] speed=%.1f%% fps=%.1f vps=%.1f\n",
                 perf.GetSpeed() * 100.0, perf.GetFPS(), perf.GetVPS());

  std::string title = s_window_title;
  const bool windowed =
      s_platform->GetWindowSystemInfo().type != WindowSystemType::Headless;
  // The renderer actually running, not the menu's pending pick: with several
  // on Windows, the title is the one place that shows which one this is.
  if (windowed && g_video_backend)
    title += " | " + g_video_backend->GetDisplayName();
  if (s_show_fps_in_title && windowed)
    title = FormatWindowTitle(title, perf.GetFPS());
  s_platform->SetTitle(title);
}
void Host_UpdateDisasmDialog() {}
void Host_JitCacheInvalidation() {}
void Host_JitProfileDataWiped() {}
void Host_RequestRenderWindowSize(int, int) {}
bool Host_RendererHasFocus() {
  return !s_platform || s_platform->IsWindowFocused();
}
bool Host_RendererHasFullFocus() { return Host_RendererHasFocus(); }
bool Host_RendererIsFullscreen() {
  return s_platform && s_platform->IsWindowFullscreen();
}
bool Host_TASInputHasFocus() { return false; }
void Host_YieldToUI() {}
void Host_TitleChanged() {}
void Host_UpdateDiscordClientID(const std::string &) {}
bool Host_UpdateDiscordPresenceRaw(const std::string &, const std::string &,
                                   const std::string &, const std::string &,
                                   const std::string &, const std::string &,
                                   std::int64_t, std::int64_t, int, int) {
  return false;
}
std::unique_ptr<GBAHostInterface>
Host_CreateGBAHost(std::weak_ptr<HW::GBA::Core>) {
  return nullptr;
}

namespace moderngekko {
struct Runtime::Impl {
  RuntimeConfig config;
  GameMetadata metadata;
  std::string title;
  std::unique_ptr<Platform> platform;
  Common::EventHook state_hook;
  // Guest-timing class stamped in the replay being played (0 = not playing),
  // checked once against the loaded module when the core starts running.
  u32 replay_timing_id = 0;
  bool replay_timing_checked = false;
  bool ui_initialized = false;
  bool controllers_initialized = false;
  bool booted = false;
  // Set when the core first reaches Running. A boot that ends without it failed
  // inside Dolphin's EmuThread (e.g. no video backend), which BootCore cannot see.
  std::atomic<bool> reached_running{false};
  std::atomic<bool> running{false};
};

namespace detail {
void SetExternalUICommon(bool external) {
  std::lock_guard lock(s_runtime_mutex);
  s_external_ui_common = external;
}

void SetBootSessionData(std::unique_ptr<BootSessionData> boot_session_data) {
  std::lock_guard lock(s_runtime_mutex);
  s_boot_session_data = std::move(boot_session_data);
}
} // namespace detail

ModuleSource ModuleSource::DynamicPath(std::filesystem::path path) {
  ModuleSource source;
  source.kind = Kind::DynamicPath;
  source.path = std::move(path);
  return source;
}

ModuleSource
ModuleSource::AttachedDescriptor(const ModernGekkoModuleDesc *descriptor) {
  ModuleSource source;
  source.kind = Kind::AttachedDescriptor;
  source.descriptor = descriptor;
  return source;
}

namespace {
// A pad profile names its device as a string ("SDL/0/Steam Deck Controller").
// That string is not stable: on a Steam Deck the same physical pad enumerates as
// "SDL/0/Steam Deck Controller" or "SDL/0/Steam Virtual Gamepad" depending on
// whether Steam Input is in play, and Dolphin resolves a profile naming an
// absent device to nothing at all -- every binding evaluates empty, so the game
// sees a centred, unpressed controller and NOTHING reports an error. That is
// what made a Deck's controller work in single player and do nothing in netplay.
//
// So: if the configured device is gone but a real gamepad is present, move the
// profile onto it. Only when the configured one is genuinely absent, so an
// explicit choice is never overridden while it still exists.
void RebindPadsToPresentDevices() {
  InputConfig *const config = Pad::GetConfig();
  if (config == nullptr)
    return;

  const std::vector<std::string> available =
      g_controller_interface.GetAllDeviceStrings();
  // Prefer a real gamepad over the keyboard/pointer pair, which is always
  // present and would otherwise look like a valid answer.
  std::vector<std::string> gamepads;
  for (const std::string &device : available) {
    if (device.starts_with("SDL/"))
      gamepads.push_back(device);
  }

  // On a Steam Deck, a pad on the Deck's own controller goes to the backend that
  // reads it from the hardware (deck_native_pad.hpp): through Steam it otherwise
  // lands on "Steam Virtual Gamepad", which can stay silent (RingOut#26). Only
  // the Deck's own pad moves; an external pad keeps its binding.
  const auto native = std::ranges::find_if(
      available, [](const std::string &d) { return RingOutDeckPad::IsDeckNative(d); });
  if (native != available.end() && std::getenv("RINGOUT_DECK_SDL_PAD") == nullptr) {
    bool native_taken = false;
    for (int i = 0; i < config->GetControllerCount(); ++i) {
      auto *const pad = config->GetController(i);
      if (pad == nullptr || pad->GetDefaultDevice().ToString() != *native)
        continue;
      native_taken = true;
      // Already on the native device but still bound by SDL names: 2.0.1's
      // CONTROLS tab switched the device without renaming and saved that, and
      // the result binds 0 of 29 for good (RingOut#26, second report). Rename
      // in place; a profile already in the native names is left untouched.
      int renamed = 0;
      for (auto &group : pad->groups) {
        for (auto &control : group->controls) {
          const std::string expr = control->control_ref->GetExpression();
          if (!RingOutDeckPad::HasSdlNames(expr))
            continue;
          control->control_ref->SetExpression(
              RingOutDeckPad::Translate(expr, RingOutDeckPad::To::Deck));
          ++renamed;
        }
      }
      if (renamed != 0) {
        std::fprintf(stderr,
                     "[input] pad %d on '%s': %d binding(s) still used SDL "
                     "names, renamed to the Deck's\n",
                     i + 1, native->c_str(), renamed);
        pad->UpdateReferences(g_controller_interface);
      }
    }
    for (int i = 0; i < config->GetControllerCount() && !native_taken; ++i) {
      auto *const pad = config->GetController(i);
      if (pad == nullptr)
        continue;
      const std::string current = pad->GetDefaultDevice().ToString();
      if (!RingOutDeckPad::IsDeckSdlPad(current))
        continue;
      std::fprintf(stderr,
                   "[input] pad %d: '%s' -> '%s' (the Deck's built-in controls, "
                   "read directly; Steam Input cannot hide them)\n",
                   i + 1, current.c_str(), native->c_str());
      for (auto &group : pad->groups) {
        for (auto &control : group->controls) {
          const std::string expr = control->control_ref->GetExpression();
          if (!expr.empty())
            control->control_ref->SetExpression(RingOutDeckPad::Translate(expr));
        }
      }
      ciface::Core::DeviceQualifier qualifier;
      qualifier.FromString(*native);
      pad->SetDefaultDevice(qualifier);
      pad->UpdateReferences(g_controller_interface);
      native_taken = true;
    }
    // The Deck's SDL names are the same physical pad as the native device:
    // never hand one to another port, or one pad drives two players (the first
    // Deck run of this fix moved pad 2 onto it).
    if (native_taken)
      std::erase_if(gamepads, [](const std::string &d) { return RingOutDeckPad::IsDeckSdlPad(d); });
  }

  // A device a WORKING port already holds is not available to a broken one.
  // Without this every absent pad was moved onto the first gamepad in the list,
  // so on the Deck in Game Mode -- where Steam Input replaces both physical
  // pads with virtual ones and neither configured name resolves -- ports 1 and
  // 2 both landed on the same device and drove the same character. A port left
  // unbound is strictly better than two ports sharing one pad: one player can
  // still play.
  std::vector<std::string> taken;
  for (int i = 0; i < config->GetControllerCount(); ++i) {
    auto *const pad = config->GetController(i);
    if (pad == nullptr)
      continue;
    const ciface::Core::DeviceQualifier &current = pad->GetDefaultDevice();
    if (!current.ToString().empty() &&
        g_controller_interface.FindDevice(current) != nullptr)
      taken.push_back(current.ToString());
  }

  for (int i = 0; i < config->GetControllerCount(); ++i) {
    auto *const pad = config->GetController(i);
    if (pad == nullptr)
      continue;
    const ciface::Core::DeviceQualifier &current = pad->GetDefaultDevice();
    if (current.ToString().empty())
      continue; // port was never configured; nothing to repair
    if (g_controller_interface.FindDevice(current) != nullptr)
      continue; // still there; leave it alone
    const auto gamepad =
        std::ranges::find_if(gamepads, [&taken](const std::string &d) {
          return std::ranges::find(taken, d) == taken.end();
        });
    if (gamepad == gamepads.end()) {
      std::fprintf(stderr,
                   "[input] pad %d is bound to '%s', which is not connected, "
                   "and no unused gamepad is available to move it to\n",
                   i + 1, current.ToString().c_str());
      continue;
    }
    std::fprintf(stderr,
                 "[input] pad %d: '%s' is not connected; rebinding to '%s'\n",
                 i + 1, current.ToString().c_str(), gamepad->c_str());
    // Measured on the Deck 2026-09-01: this happens when Steam Input replaces
    // the physical pads with virtual ones, and in that state the pad reads
    // centred and unpressed however well the rebinding went. Nothing here can
    // tell a device that will answer from one that will not, so say what fixed
    // it rather than leaving a silent pad.
    std::fprintf(stderr,
                 "[input]   if this pad does nothing in game, turn Steam Input "
                 "off for this shortcut and relaunch\n");
    pad->SetDefaultDevice(*gamepad);
    pad->UpdateReferences(g_controller_interface);
    taken.push_back(*gamepad);
  }

  // A dead pad is SILENT: Dolphin resolves an expression against a device that
  // does not provide it to nothing at all, and reports neither a warning nor an
  // error. Three Game Mode rounds were spent guessing at that, so the state
  // that decides it is now always in the log -- what the emulator can see, and
  // how much of each pad actually bound.
  std::fprintf(stderr, "[input] devices dolphin can see:\n");
  for (const std::string &device : available)
    std::fprintf(stderr, "[input]   %s\n", device.c_str());

  // The full control list is opt-in: it is ~50 names per device, and it only
  // matters when a device's controls are suspected of being named differently
  // from what the profile binds. RINGOUT_INPUT_DEBUG=1 turns it on.
  for (const std::string &device :
       std::getenv("RINGOUT_INPUT_DEBUG") != nullptr
           ? available
           : std::vector<std::string>{}) {
    if (!device.starts_with("SDL/"))
      continue;
    ciface::Core::DeviceQualifier qualifier;
    qualifier.FromString(device);
    const std::shared_ptr<ciface::Core::Device> found =
        g_controller_interface.FindDevice(qualifier);
    if (found == nullptr)
      continue;
    std::string names;
    for (const ciface::Core::Device::Input *const input : found->Inputs()) {
      names += input->GetName();
      names += ' ';
    }
    std::fprintf(stderr, "[input] '%s' controls: %s\n", device.c_str(),
                 names.c_str());
  }
  for (int i = 0; i < config->GetControllerCount(); ++i) {
    auto *const pad = config->GetController(i);
    if (pad == nullptr)
      continue;
    int refs = 0;
    int bound = 0;
    for (auto &group : pad->groups) {
      for (auto &control : group->controls) {
        ++refs;
        if (control->control_ref->BoundCount() > 0)
          ++bound;
      }
    }
    if (refs == 0)
      continue;
    std::fprintf(stderr, "[input] pad %d on '%s': %d of %d controls bound\n",
                 i + 1, pad->GetDefaultDevice().ToString().c_str(), bound, refs);
  }
}

// Checks the configured module against this build's CPU ABI and the disc it was
// generated for. A module that fails validation is fatal unless the caller
// opted into the interpreter, in which case it is dropped from the config.
std::optional<RuntimeError> ResolveModuleSource(RuntimeConfig &config,
                                                const GameMetadata &metadata) {
  const ModernGekkoModuleRequirements requirements = {
      MODERNGEKKO_CPU_ABI_VERSION, static_cast<std::uint32_t>(sizeof(CPUState)),
      metadata.disc_id.c_str()};
  ModuleLibrary validation_library;
  ModuleLoadResult module_result{};
  if (config.module.kind == ModuleSource::Kind::DynamicPath)
    module_result =
        validation_library.Open(config.module.path.string(), requirements);
  else if (config.module.kind == ModuleSource::Kind::AttachedDescriptor)
    module_result =
        validation_library.Attach(config.module.descriptor, requirements);
  else if (!config.allow_interpreter)
    return RuntimeError{
        RuntimeErrorCode::ModuleRequired,
        "no native module was supplied; use allow_interpreter explicitly"};

  if (config.module.kind != ModuleSource::Kind::None &&
      module_result.status != ModuleLoadStatus::Ok) {
    if (!config.allow_interpreter) {
      std::string message = "native module was rejected";
      if (module_result.status == ModuleLoadStatus::DescriptorRejected)
        message += ": " + std::string(moderngekko_module_status_string(
                              module_result.validation_status));
      return RuntimeError{RuntimeErrorCode::ModuleRejected, std::move(message)};
    }
    config.module = {};
  }
  // The guests' code sites exist only in a module built by setup.sh --spawn/--heihachi (gate group 1).
  {
    const auto* groups =
        static_cast<const std::uint32_t*>(validation_library.GetSymbol("staticrecomp_gate_groups"));
    RecompGuest::SetModuleGateGroups(groups ? *groups : 0u);
  }
  validation_library.Close();
  return {};
}

// Dolphin's CreateDirectories() already makes Load/Textures/, but nothing
// creates the two folders a player is actually told to use, and an empty
// Load/ gives no hint of what belongs in it.
//
// GRS/ and not GRSEAF/: GetTextureDirectoriesWithGameId() takes the
// region-specific directory ONLY if it exists and otherwise falls back to the
// 3-character ID -- an else, not a union. So creating an empty GRSEAF/ would
// SHADOW GRS/ and silently kill every region-free pack. Most SoulCalibur II
// packs are authored against another release (the HDFont pack this was tested
// with targets GRSEPS, "SC2 Plus"), so the region-free folder is the one that
// has to exist and the region-specific one must not be created empty.
void ScaffoldModDirectories(const std::filesystem::path &user_directory) {
  std::error_code ec;
  const auto load = user_directory / "Load";
  std::filesystem::create_directories(load / "Textures" / "GRS", ec);
  std::filesystem::create_directories(load / "Mods", ec);

  const auto readme = load / "README.txt";
  if (std::filesystem::exists(readme, ec))
    return;
  std::ofstream out(readme, std::ios::trunc);
  if (!out)
    return;
  out << R"(What goes in here
=================

Textures/GRS/     One HD texture pack, unpacked (the .png files themselves).
                  GRS is deliberate: it matches any region of the disc, and
                  most SoulCalibur II packs are built against a release other
                  than yours. If you make a folder named for your exact disc
                  (GRSEAF, GRSJAF, GRSPAF) it REPLACES this one rather than
                  adding to it, so packs sitting in GRS stop loading.

Mods/<name>/      One folder per texture mod. Each shows up in the MODS tab of
                  the in-game menu (Escape) and can be turned on and off there.
                  Where a mod and the HD pack replace the same texture, the
                  mod wins.

Both are read at startup. Turning texture packs off entirely is the Video tab.

Character skins from GameBanana are a different thing: they patch root.olk
with olkviewer, on disk, and are not listed here. See the MODS tab for whether
your game data has been modified and what that does to netplay.
)";
  out.close();
}

void InitializeUICommon(const std::filesystem::path &user_directory) {
  UICommon::SetUserDirectory(user_directory.string());
  // Only DolphinQt's main() called this, so running headless/NoGUI left the
  // user directory without StateSaves/, Screenshots/, Logs/, Maps/ etc. and
  // anything writing there failed with "failed to create file" -- savestates
  // in particular.
  UICommon::CreateDirectories();
  ScaffoldModDirectories(user_directory);
  UICommon::Init();
  // Dolphin's default non-Windows alert handler answers "No" to every
  // question, and ASSERT's PanicYesNo treats "No" as "don't ignore" ->
  // Crash(). A GFX FIFO hiccup then kills the whole game (seen live: dual
  // core desync mid-session, SIGILL). There is no UI to ask, so log the
  // alert and always pick the continue path.
  Common::RegisterMsgAlertHandler([](const char *caption, const char *text,
                                     bool yes_no, Common::MsgType style) -> bool {
    std::fprintf(stderr, "[alert] %s: %s\n", caption, text);
    return true;
  });
}

std::unique_ptr<Platform> CreateHostPlatform(const RuntimeConfig &config) {
  if (config.headless)
    return Platform::CreateHeadlessPlatform();
#ifdef _WIN32
  return Platform::CreateWin32Platform();
#endif
#ifdef MODERNGEKKO_HAVE_COCOA
  return Platform::CreateMacOSPlatform();
#endif
#ifdef HAVE_X11
  if (config.window_system != WindowSystem::Wayland)
    return Platform::CreateX11Platform();
#endif
#ifdef HAVE_WAYLAND
  if (config.window_system != WindowSystem::X11)
    return Platform::CreateWaylandPlatform();
#endif
  return nullptr;
}

void ApplyCoreSettings(const GameMetadata &metadata) {
  Config::SetBase(Config::MAIN_CPU_CORE, PowerPC::CPUCore::StaticRecomp);
  // Dolphin defaults CPUThread=false (single-core) on desktop, which runs the
  // GPU synchronously on the CPU thread — every full-screen XFB blit / texture
  // upload (heavy during FMV) then stalls the recompiled core. Dual-core moves
  // the GPU to its own thread (matching real GC's async GP), the biggest perf
  // win for FMV/gameplay. The recomp core drives the FIFO like any CPU core, so
  // this is orthogonal to StaticRecomp.
  // ...except when hashing state per frame. Dual-core has the GPU thread
  // writing guest RAM asynchronously, so RAM read at a CPU frame boundary is
  // racy by construction and two runs would differ whether or not the core is
  // deterministic. The determinism harness therefore needs single-core, or it
  // measures its own noise.
  //
  // RINGOUT_DETERMINISM_DUALCORE=1 lifts that, so the harness can measure the
  // configuration netplay actually ships (dual-core + a deterministic GPU
  // thread) instead of one it does not. It is only sound alongside the quiesce
  // in RecompDeterminism::OnFrame -- without that the hashes race and the run
  // measures its own noise, which is the trap this whole comment is about. Left
  // opt-in so every previously verified result keeps its exact shape.
  const bool determinism_dual_core =
      RecompDeterminism::IsActive() &&
      std::getenv("RINGOUT_DETERMINISM_DUALCORE") != nullptr;
  // RINGOUT_DETERMINISM_ASPLAYED (NOHASH only): dual-core with the GPU thread in
  // the player's "auto" mode, not the deterministic one -- see IsAsPlayed.
  const bool determinism_as_played = RecompDeterminism::IsAsPlayed();
  Config::SetBase(Config::MAIN_CPU_THREAD, !RecompDeterminism::IsActive() ||
                                               determinism_dual_core || determinism_as_played);

  // Fast disc loading changes WHEN loads finish, and so every frame after the first one. The scripted
  // routes and their known hashes were all recorded at real disc speed; keep the harness there unless a
  // run asks for the player's default (RINGOUT_DETERMINISM_FASTDISC=1).
  if (RecompDeterminism::IsActive() && std::getenv("RINGOUT_DETERMINISM_FASTDISC") == nullptr)
    Config::SetBase(Config::MAIN_FAST_DISC_SPEED, false);

  // Pinned, not derived from the host. Dolphin used to set this from the CPU's
  // core count in Core::EmuThread, which meant the same game ran different DSP
  // emulation on different machines -- and netplay never synced it (the server
  // sends dsp_hle and dsp_enable_jit only), so two peers could differ with no
  // warning. That is the same class of hazard as the RTC and single-core pins
  // below, and it applies between two Linux machines as much as across
  // platforms.
  //
  // false is Dolphin's own default for the setting (MainSettings.cpp), and is
  // the reproducible choice: the DSP runs on the CPU thread rather than one
  // whose scheduling the host decides.
  Config::SetBase(Config::MAIN_DSP_THREAD, false);
  // Keep the video thread within ~2M guest cycles (~4 ms) of the CPU thread. During the intro
  // movie the CPU thread is busy decoding and the video thread can fall so far behind that the
  // game reuses FIFO/display-list memory before it is read: "GFX FIFO: Unknown Opcode" (and
  // "cmd2 = ...") in 4 of 4 dual-core runs on the 2-core Windows laptop, 0 of 4 at this
  // distance. Dolphin's own 200000 default stopped them too but cost 14% of fight fps; this
  // distance plus the proportional polling in Fifo::WaitForGpuThread is what the game needs.
  // Only the non-deterministic GPU thread reads these; netplay, replays and the hash harness
  // run the deterministic one and are unaffected.
  Config::SetBase(Config::MAIN_SYNC_GPU, true);
  Config::SetBase(Config::MAIN_SYNC_GPU_MAX_DISTANCE, 2000000);
  Config::SetBase(Config::MAIN_SYNC_GPU_MIN_DISTANCE, -2000000);
  if (determinism_dual_core && !determinism_as_played)
    Config::SetBase(Config::MAIN_GPU_DETERMINISM_MODE,
                    std::string("fake-completion"));
  if (RecompDeterminism::IsActive()) {
    // Pin the clock the same way NetPlayServer does (NetPlayServer.cpp:2088):
    // the RTC is converted to timebase ticks at boot, so two runs started
    // seconds apart diverge from frame 0 through every value the game seeds
    // from it. Forced here rather than left to the ini, because the setting is
    // spelled EnableCustomRTC and getting that wrong fails silently -- which is
    // exactly what happened to the first attempt at this measurement.
    Config::SetBase(Config::MAIN_CUSTOM_RTC_ENABLE, true);
    Config::SetBase(Config::MAIN_CUSTOM_RTC_VALUE, 0x386D4380u);
  }
  // The OS scheduler spins in an idle loop waiting for an interrupt to wake a
  // task. Without idle-skip the recomp core burns real wall-time executing that
  // spin, which halved FMV / gameplay speed (movies ran in slow-motion).
  // Pointing the core's idle-skip at that PC makes CoreTiming fast-forward to
  // the next event instead → full 60fps. (Idle-skip is the standard Dolphin
  // approach; only the PC is game-specific.)
  //
  // The address is per-build, so InspectGame finds the loop in the DOL rather
  // than this being a constant per disc ID -- which is what lets a disc from
  // another region run at full speed without a new constant here. It resolves
  // to 0x80185DEC on GRSEAF (the value this was, hand-found) and 0x8017F35C on
  // GRSJAF. GRSEPS, the "SC2 Plus" community mod, appends its own code at
  // 0x80476000 and hooks the base text in place rather than relocating it, so
  // its scheduler and idle loop stay where GRSEAF's are and it detects to the
  // same address.
  //
  // Left unset when no single loop matches: idle-skip then stays off, exactly
  // as it was for every disc but this one before.
  if (metadata.idle_pc)
    Config::SetBase(Config::MAIN_STATICRECOMP_IDLE_PC, *metadata.idle_pc);
}

// The renderer picked in the in-game menu (RecompMenu.cpp, same key). Applied
// here, at startup, because Dolphin cannot switch backends under a running
// session. Only honoured if this build has that backend: a Dolphin.ini copied
// from Windows ("D3D12") to a Linux install must not leave the game unable to
// draw.
const Config::Info<std::string> RECOMP_RENDERER{{Config::System::Main, "RecompMenu", "Renderer"},
                                                ""};

bool RendererIsBuiltIn(const std::string &name) {
  for (const auto &backend : VideoBackendBase::GetAvailableBackends())
    if (backend->GetConfigName() == name)
      return true;
  return false;
}

// Whether a menu-picked renderer can actually start here. Built in is not
// enough for Vulkan on Windows: it needs vulkan-1.dll from the GPU driver, and
// without it the launch dies before the menu exists -- the player could never
// get back to change it. So probe the loader and fall back to the default.
#ifdef _WIN32
// Whether Vulkan can actually run here, not just whether its loader exists.
// vulkan-1.dll is installed by some applications on machines whose GPU driver
// has no Vulkan at all, and with Vulkan as the default such a machine would
// fail at launch -- before the menu exists to switch away. So: load the
// loader, create a bare instance, and count the GPUs it reports.
bool VulkanHasGpu() {
  HMODULE lib = LoadLibraryW(L"vulkan-1.dll");
  if (!lib)
    return false;
  bool ok = false;
  const auto get_proc =
      reinterpret_cast<PFN_vkGetInstanceProcAddr>(GetProcAddress(lib, "vkGetInstanceProcAddr"));
  const auto create = get_proc ? reinterpret_cast<PFN_vkCreateInstance>(
                                     get_proc(VK_NULL_HANDLE, "vkCreateInstance"))
                               : nullptr;
  VkApplicationInfo app{};
  app.sType = VK_STRUCTURE_TYPE_APPLICATION_INFO;
  app.apiVersion = VK_API_VERSION_1_0;
  VkInstanceCreateInfo info{};
  info.sType = VK_STRUCTURE_TYPE_INSTANCE_CREATE_INFO;
  info.pApplicationInfo = &app;
  VkInstance instance = VK_NULL_HANDLE;
  if (create && create(&info, nullptr, &instance) == VK_SUCCESS) {
    const auto enumerate = reinterpret_cast<PFN_vkEnumeratePhysicalDevices>(
        get_proc(instance, "vkEnumeratePhysicalDevices"));
    const auto destroy =
        reinterpret_cast<PFN_vkDestroyInstance>(get_proc(instance, "vkDestroyInstance"));
    uint32_t gpus = 0;
    ok = enumerate && enumerate(instance, &gpus, nullptr) == VK_SUCCESS && gpus > 0;
    if (destroy)
      destroy(instance, nullptr);
  }
  FreeLibrary(lib);
  return ok;
}
#endif

bool RendererCanStart(const std::string &name) {
  if (!RendererIsBuiltIn(name))
    return false;
#ifndef _WIN32
  // OpenGL is compiled into the Linux runtime but cannot initialise there
  // ("Failed to initialize video backend!"); the menu does not offer it, and an
  // ini that names it anyway must not lock the player out.
  if (name == "OGL")
    return false;
#endif
#ifdef _WIN32
  if (name == "Vulkan" && !VulkanHasGpu())
    return false;
#endif
  return true;
}

void ApplyGraphicsSettings(const GraphicsSettings &graphics, bool headless) {
  const std::string chosen = Config::Get(RECOMP_RENDERER);
  std::string backend;
  if (!graphics.backend.empty()) {
    backend = graphics.backend;  // an explicit --graphics wins
  } else if (headless) {
    backend = "Null";
  } else if (!chosen.empty() && RendererCanStart(chosen)) {
    backend = chosen;  // picked in the in-game menu
  } else {
    if (!chosen.empty())
      std::fprintf(stderr, "[video] renderer '%s' from the menu cannot start here\n",
                   chosen.c_str());
#ifdef _WIN32
    // Vulkan on Windows too, wherever it can run: on the test laptop (AMD APU,
    // 2026-09-30) Direct3D 11 cost 36% more CPU per frame with a cold shader
    // cache -- over half of it Microsoft's HLSL compiler -- and hands-on play
    // was faster on Vulkan with the cache warm as well. It is also the only
    // renderer Linux and the Deck run, so the best-tested one. Direct3D 11
    // ships with Windows itself, so it stays the fallback for machines with no
    // working Vulkan driver. Every renderer remains one menu pick away.
    if (RendererCanStart("Vulkan")) {
      backend = "Vulkan";
    } else {
      std::fprintf(stderr, "[video] no working Vulkan driver -- using Direct3D 11\n");
      backend = "D3D";
    }
#else
    backend = "Vulkan";
#endif
  }
  Config::SetBase(Config::MAIN_GFX_BACKEND, backend);
  if (!headless)
    std::fprintf(stderr, "[video] renderer: %s\n", backend.c_str());
  if (graphics.internal_resolution_scale)
    Config::SetBase(Config::GFX_EFB_SCALE, *graphics.internal_resolution_scale);
  // --widescreen still sets the widescreen hack + ForceWide pair, which is what
  // discs without a mapped 16:9 mode get. The US, JP, PAL and SC2 Plus discs have their
  // OWN 16:9 mode, and the hack distorts their 2D screens (RingOut#10):
  // RecompWidescreen migrates the hack to that mode on the first frame, so this
  // flag means "widescreen" for every disc. Alt+W and the VIDEO row go through
  // RecompWidescreen::Toggle.
  // Only forced when --widescreen is passed; otherwise the value saved by the
  // in-game menu (Alt+W / Settings) carries over between launches.
  if (graphics.widescreen) {
    Config::SetBase(Config::GFX_WIDESCREEN_HACK, *graphics.widescreen);
    Config::SetBase(Config::GFX_ASPECT_RATIO, *graphics.widescreen
                                                  ? AspectMode::ForceWide
                                                  : AspectMode::Auto);
  }
  Config::SetBase(Config::GFX_SHADER_CACHE, true);
  Config::SetBase(Config::GFX_SHADER_COMPILATION_MODE,
                  ShaderCompilationMode::AsynchronousUberShaders);
  Config::SetBase(Config::GFX_WAIT_FOR_SHADERS_BEFORE_STARTING, true);
}

// Resolves audio.backend to something this host actually offers, writing the
// choice back so GetConfig() reports what is really in use.
void ApplyAudioSettings(AudioSettings &audio, bool headless) {
  const std::vector<std::string> audio_backends =
      AudioCommon::GetSoundBackends();
  if (headless) {
    audio.backend = BACKEND_NULLSOUND;
  } else if (audio.backend.empty() ||
             std::ranges::find(audio_backends, audio.backend) ==
                 audio_backends.end()) {
    audio.backend = AudioCommon::GetDefaultSoundBackend();
    if (audio.backend == BACKEND_NULLSOUND) {
      const auto available =
          std::ranges::find_if(audio_backends, [](const std::string &backend) {
            return backend != BACKEND_NULLSOUND;
          });
      if (available != audio_backends.end())
        audio.backend = *available;
    }
  }
  Config::SetBase(Config::MAIN_AUDIO_BACKEND, audio.backend);
}

void ApplyModuleSourceToJit(const ModuleSource &module) {
  auto &jit = Core::System::GetInstance().GetJitInterface();
  if (module.kind == ModuleSource::Kind::DynamicPath)
    jit.SetStaticRecompModuleSource(
        StaticRecompModuleSource::Dynamic(module.path.string()));
  else if (module.kind == ModuleSource::Kind::AttachedDescriptor)
    jit.SetStaticRecompModuleSource(StaticRecompModuleSource::Attached(
        reinterpret_cast<const StaticRecompModuleDesc *>(module.descriptor)));
  else
    jit.SetStaticRecompModuleSource({});
}

// Takes whatever boot session data a host (netplay) staged for this run; the
// slot is one-shot, so it is cleared whether or not anything was there.
std::unique_ptr<BootParameters> TakeBootParameters(const std::string &main_dol) {
  std::lock_guard lock(s_runtime_mutex);
  std::unique_ptr<BootParameters> boot;
  if (s_boot_session_data)
    boot = BootParameters::GenerateFromFile(main_dol,
                                            std::move(*s_boot_session_data));
  else
    boot = BootParameters::GenerateFromFile(main_dol);
  s_boot_session_data.reset();
  return boot;
}

// --- fps watch ---------------------------------------------------------------
// One launch.log line for each second the game runs below full speed, saying
// what the machine was doing: speed, fps, process CPU and the busiest threads.
// A player's "it's slow" report then names the cause (the game thread pinned
// at 100%, the GPU thread, the audio thread...) instead of starting a guessing
// game. Plus one line at start naming the CPU and GPU. RINGOUT_FPS_WATCH=0 turns
// it off; RINGOUT_FPS_WATCH=<percent> moves the threshold. The idea is from Wind Waker Recomp's fps_watch (2026-10-03).
struct ThreadSample {
  unsigned long long id;
  std::string name;
  unsigned long long t100ns; // user + kernel time, in 100 ns units
};

#ifdef _WIN32
std::vector<ThreadSample> SampleThreads() {
  std::vector<ThreadSample> out;
  using GetThreadDescriptionFn = HRESULT(WINAPI *)(HANDLE, PWSTR *);
  static const auto get_description = reinterpret_cast<GetThreadDescriptionFn>(
      GetProcAddress(GetModuleHandleW(L"kernel32.dll"), "GetThreadDescription"));
  const HANDLE snap = CreateToolhelp32Snapshot(TH32CS_SNAPTHREAD, 0);
  if (snap == INVALID_HANDLE_VALUE)
    return out;
  THREADENTRY32 te{};
  te.dwSize = sizeof(te);
  const DWORD pid = GetCurrentProcessId();
  for (BOOL ok = Thread32First(snap, &te); ok; ok = Thread32Next(snap, &te)) {
    if (te.th32OwnerProcessID != pid)
      continue;
    const HANDLE h = OpenThread(THREAD_QUERY_LIMITED_INFORMATION, FALSE, te.th32ThreadID);
    if (!h)
      continue;
    FILETIME created, exited, kernel, user;
    if (GetThreadTimes(h, &created, &exited, &kernel, &user)) {
      ThreadSample s{te.th32ThreadID, {}, 0};
      s.t100ns = ((static_cast<unsigned long long>(kernel.dwHighDateTime) << 32) | kernel.dwLowDateTime) +
                 ((static_cast<unsigned long long>(user.dwHighDateTime) << 32) | user.dwLowDateTime);
      PWSTR wide = nullptr;
      if (get_description && SUCCEEDED(get_description(h, &wide)) && wide && *wide) {
        char name[128] = {};
        WideCharToMultiByte(CP_UTF8, 0, wide, -1, name, sizeof(name) - 1, nullptr, nullptr);
        s.name = name;
      }
      if (wide)
        LocalFree(wide);
      if (s.name.empty())
        s.name = fmt::format("tid {}", te.th32ThreadID);
      out.push_back(std::move(s));
    }
    CloseHandle(h);
  }
  CloseHandle(snap);
  return out;
}

std::string CpuModelName() {
  char buf[256] = {};
  DWORD size = sizeof(buf);
  if (RegGetValueA(HKEY_LOCAL_MACHINE, "HARDWARE\\DESCRIPTION\\System\\CentralProcessor\\0",
                   "ProcessorNameString", RRF_RT_REG_SZ, nullptr, buf, &size) == ERROR_SUCCESS)
    return buf;
  return "unknown CPU";
}
#else
std::vector<ThreadSample> SampleThreads() {
  std::vector<ThreadSample> out;
  static const long clk = sysconf(_SC_CLK_TCK);
  std::error_code ec;
  for (const auto &entry : std::filesystem::directory_iterator("/proc/self/task", ec)) {
    ThreadSample s{0, {}, 0};
    s.id = std::strtoull(entry.path().filename().c_str(), nullptr, 10);
    std::ifstream comm(entry.path() / "comm");
    std::getline(comm, s.name);
    std::ifstream stat_file(entry.path() / "stat");
    std::string stat((std::istreambuf_iterator<char>(stat_file)), std::istreambuf_iterator<char>());
    // The name sits in parentheses and may contain spaces ("Audio thread - "),
    // so count fields after the LAST ')': utime and stime are the 12th and 13th.
    const auto close = stat.rfind(')');
    if (close == std::string::npos || clk <= 0)
      continue;
    std::istringstream fields(stat.substr(close + 2));
    std::string field;
    unsigned long long utime = 0, stime = 0;
    for (int i = 1; i <= 13 && fields >> field; ++i) {
      if (i == 12)
        utime = std::strtoull(field.c_str(), nullptr, 10);
      if (i == 13)
        stime = std::strtoull(field.c_str(), nullptr, 10);
    }
    s.t100ns = (utime + stime) * 10000000ull / static_cast<unsigned long long>(clk);
    out.push_back(std::move(s));
  }
  return out;
}

std::string CpuModelName() {
  std::ifstream cpuinfo("/proc/cpuinfo");
  for (std::string line; std::getline(cpuinfo, line);) {
    if (line.rfind("model name", 0) == 0) {
      const auto colon = line.find(':');
      if (colon != std::string::npos)
        return line.substr(line.find_first_not_of(' ', colon + 1));
    }
  }
  return "unknown CPU";
}
#endif

class FpsWatch {
public:
  void Tick() {
    // RINGOUT_FPS_WATCH: unset = on at 95%; 0 = off; a number = the threshold in
    // percent of full speed (101 logs every second, for a whole-session trace).
    static const double threshold = [] {
      const char *v = std::getenv("RINGOUT_FPS_WATCH");
      if (!v || !*v)
        return 0.95;
      const double pct = std::strtod(v, nullptr);
      return pct > 0.0 ? pct / 100.0 : 0.0;
    }();
    if (threshold <= 0.0)
      return;
    auto &system = Core::System::GetInstance();
    if (!m_header && g_video_backend && Core::GetState(system) == Core::State::Running) {
      std::string gpu = g_backend_info.AdapterName;
      if (g_Config.iAdapter >= 0 && static_cast<size_t>(g_Config.iAdapter) < g_backend_info.Adapters.size())
        gpu = g_backend_info.Adapters[g_Config.iAdapter];
      std::fprintf(stderr, "[fps-watch] cpu: %s (%u threads) | gpu: %s | renderer: %s\n",
                   CpuModelName().c_str(), std::thread::hardware_concurrency(),
                   gpu.empty() ? "unknown" : gpu.c_str(), g_video_backend->GetDisplayName().c_str());
      m_header = true;
    }
    if (Core::GetState(system) != Core::State::Running) {
      m_prev.clear(); // paused: the next running second starts a fresh sample
      m_run = 0;
      return;
    }
    const auto now = std::chrono::steady_clock::now();
    std::vector<ThreadSample> threads = SampleThreads();
    std::unordered_map<unsigned long long, unsigned long long> cur;
    for (const auto &t : threads)
      cur[t.id] = t.t100ns;
    const bool have_prev = !m_prev.empty();
    const double wall = std::chrono::duration<double>(now - m_prev_time).count();
    std::unordered_map<unsigned long long, unsigned long long> prev = std::move(m_prev);
    m_prev = std::move(cur);
    m_prev_time = now;
    if (!have_prev || wall <= 0.2 || ++m_seconds < 3) // boot noise; perf metrics still settling
      return;

    const double speed = system.GetPerfMetrics().GetSpeed();
    if (!(speed < threshold)) {
      m_run = 0;
      return;
    }
    ++m_run;
    if (m_run > 10 && m_run % 10 != 0)
      return; // a long slow stretch: every 10th second, not every second

    std::vector<std::pair<double, std::string>> busy;
    double total = 0.0;
    for (const auto &t : threads) {
      const auto it = prev.find(t.id);
      if (it == prev.end() || t.t100ns < it->second)
        continue;
      const double pct = (t.t100ns - it->second) / 1e5 / wall; // 100 ns -> % of one core
      total += pct;
      busy.emplace_back(pct, t.name);
    }
    std::ranges::sort(busy, std::greater<>{});
    std::string top;
    for (size_t i = 0; i < busy.size() && i < 4; ++i) {
      if (busy[i].first < 1.0)
        break;
      top += fmt::format("{}{} {:.0f}%", top.empty() ? "" : ", ", busy[i].second, busy[i].first);
    }
    const auto &perf = system.GetPerfMetrics();
    std::fprintf(stderr, "[fps-dip] speed=%.0f%% fps=%.1f vps=%.1f process_cpu=%.0f%% | %s%s\n",
                 speed * 100.0, perf.GetFPS(), perf.GetVPS(), total, top.c_str(),
                 m_run == 10 ? " (still slow: logging every 10th second from now)" : "");
  }

private:
  std::unordered_map<unsigned long long, unsigned long long> m_prev;
  std::chrono::steady_clock::time_point m_prev_time{};
  bool m_header = false;
  int m_run = 0;
  int m_seconds = 0;
};

// Dolphin only refreshes the window title from its own Host_UpdateTitle calls,
// which stop while the core is paused, so drive it from here at ~1 Hz. The
// inner loop sleeps in 100 ms slices so a stop request is honoured promptly.
// The same tick drives the fps watch above.
std::jthread StartTitleThread() {
  return std::jthread([](std::stop_token stop_token) {
    FpsWatch fps_watch;
    while (!stop_token.stop_requested()) {
      Host_UpdateTitle({});
      fps_watch.Tick();
      for (int i = 0; i < 10 && !stop_token.stop_requested(); ++i)
        std::this_thread::sleep_for(std::chrono::milliseconds(100));
    }
  });
}
} // namespace

Runtime::Runtime(std::unique_ptr<Impl> impl) : m_impl(std::move(impl)) {}

RuntimeCreateResult Runtime::Create(RuntimeConfig config) {
  std::lock_guard lock(s_runtime_mutex);
  if (s_runtime_active)
    return {
        {},
        RuntimeError{RuntimeErrorCode::AlreadyActive,
                     "only one ModernGekko runtime may be active per process"}};

  GameInspectResult inspected = InspectGame(config.game_root);
  if (!inspected)
    return {{}, RuntimeError{RuntimeErrorCode::InvalidGame, inspected.error}};

  if (auto error = ResolveModuleSource(config, *inspected.metadata))
    return {{}, std::move(*error)};

  auto impl = std::make_unique<Impl>();
  impl->config = std::move(config);
  impl->metadata = std::move(*inspected.metadata);
  impl->title = impl->config.window_title.value_or(
      std::string(MODERNGEKKO_PROJECT_NAME) + " " + MODERNGEKKO_PROJECT_VERSION);

  if (!s_external_ui_common) {
    InitializeUICommon(impl->config.user_directory);
    impl->ui_initialized = true;
  }

  // Before anything can boot or connect: does the extracted game data still
  // match the disc it came from? Netplay and the MODS tab both read the answer,
  // and the hash is cached against root.olk's size and mtime so this is only
  // expensive the first time and after an actual patch.
  RecompGameData::Initialize(impl->config.game_root.string(),
                             impl->config.user_directory.string());
  // Guest characters are trusted only when their archive was built from THIS root.olk.
  RecompGuest::Initialize(impl->config.game_root.string(), RecompGameData::Get().current);

  impl->platform = CreateHostPlatform(impl->config);
  if (!impl->platform || !impl->platform->Init()) {
    if (impl->ui_initialized)
      UICommon::Shutdown();
    return {{},
            RuntimeError{RuntimeErrorCode::PlatformUnavailable,
                         "the requested Dolphin host platform is unavailable"}};
  }

  UICommon::InitControllers(impl->platform->GetWindowSystemInfo());
  impl->controllers_initialized = true;
  RebindPadsToPresentDevices();
  // EmuThread reloads GCPadNew.ini at boot (Core.cpp, Pad::LoadConfig), which
  // put every repair above back the way the file had it. Repeat it there. On a
  // Deck launched through Steam that reload was the whole of RingOut#26: the
  // pad went back to 'SDL/0/Steam Deck Controller', which Game Mode hides, and
  // the Deck's own controls read nothing (2026-11-30, on hardware).
  Pad::SetAfterLoadConfigHook(RebindPadsToPresentDevices);
  impl->platform->SetTitle(impl->title);

  ApplyCoreSettings(impl->metadata);
  ApplyGraphicsSettings(impl->config.graphics, impl->config.headless);
  ApplyAudioSettings(impl->config.audio, impl->config.headless);
  Config::SetBase(Config::MAIN_INPUT_BACKGROUND_INPUT,
                  impl->config.input.background_input);
  ApplyModuleSourceToJit(impl->config.module);

  s_runtime_active = true;
  s_platform = impl->platform.get();
  s_window_title = impl->title;
  s_show_fps_in_title = impl->config.show_fps_in_title;
  return {std::unique_ptr<Runtime>(new Runtime(std::move(impl))), {}};
}

Runtime::~Runtime() {
  RequestStop();
  if (m_impl->booted) {
    Core::Stop(Core::System::GetInstance());
    Core::Shutdown(Core::System::GetInstance());
  }
  m_impl->state_hook = {};
  Pad::SetAfterLoadConfigHook({});
  if (m_impl->controllers_initialized)
    UICommon::ShutdownControllers();
  if (m_impl->ui_initialized)
    UICommon::Shutdown();
  std::lock_guard lock(s_runtime_mutex);
  s_platform = nullptr;
  s_window_title.clear();
  s_show_fps_in_title = true;
  s_runtime_active = false;
}

RuntimeRunResult Runtime::Run() {
  if (m_impl->running.exchange(true))
    return {RuntimeExitReason::BootFailed,
            RuntimeError{RuntimeErrorCode::InvalidState,
                         "runtime is already running"}};

  // The guests' session is decided BEFORE the boot parameters exist: generating them builds the disc
  // from the game folder, and that is when root.olk is bound to a host file. On whenever their data
  // is installed and valid; RINGOUT_GUESTS=0 turns them off.
  {
    const char* const env = std::getenv("RINGOUT_GUESTS");
    RecompGuest::SetSession(!(env && env[0] == '0'));
  }
  std::unique_ptr<BootParameters> boot =
      TakeBootParameters(m_impl->metadata.main_dol.string());
  if (!boot) {
    m_impl->running = false;
    return {RuntimeExitReason::BootFailed,
            RuntimeError{RuntimeErrorCode::BootFailed,
                         "Dolphin rejected the extracted disc"}};
  }
  // Replays are armed BEFORE the core boots. A .dtm covers the session from
  // power-on -- Dolphin can anchor one to a savestate, but this port does not,
  // so both paths are set up here and nowhere else.
  //
  // The pad plumbing already exists: SI_DeviceGCController calls
  // HandleMoviePadStatus on every poll, which plays a recorded pad back or
  // records the live one. Nothing had ever turned it on.
  auto& movie = Core::System::GetInstance().GetMovie();
  // A rebuilt session shares this process's MovieManager, and nothing clears
  // its mode when a session ends -- Shutdown() empties the buffers and leaves
  // PlayMode alone. Both BeginRecordingInput and PlayInput require
  // PlayMode::None, so the SECOND replay in one process was refused: recording
  // a match and then playing one back from the menu failed with "could not read
  // the replay" on a file that was perfectly readable.
  if (movie.IsMovieActive())
    movie.EndPlayInput(false);
  if (!m_impl->config.replay_movie.empty()) {
    std::optional<std::string> savestate_path;
    if (!movie.PlayInput(m_impl->config.replay_movie.string(), &savestate_path)) {
      m_impl->running = false;
      return {RuntimeExitReason::BootFailed,
              RuntimeError{RuntimeErrorCode::InvalidState,
                           "could not read the replay: " +
                               m_impl->config.replay_movie.string()}};
    }
    // Read-only, or playback would overwrite the file it is playing the moment
    // the recording runs out of input.
    movie.SetReadOnly(true);
    RecompMenu::SetActiveReplay(m_impl->config.replay_movie.filename().string());
    // Which guest timing was this recorded under? Replays saved by this runtime
    // carry "RO" + the module's timing class in the header's last reserved bytes
    // (DTMHeader::reserved2, offset 245). Anything older has no marker and was
    // recorded before --direct-calls existed, i.e. under dispatcher timing (1).
    {
      m_impl->replay_timing_id = 1;
      m_impl->replay_timing_checked = false;
      std::ifstream dtm(m_impl->config.replay_movie, std::ios::binary);
      char marker[3] = {};
      if (dtm.seekg(245) && dtm.read(marker, 3) && marker[0] == 'R' && marker[1] == 'O' &&
          marker[2] != 0)
        m_impl->replay_timing_id = static_cast<unsigned char>(marker[2]);
    }
    std::fprintf(stderr, "[replay] playing %s\n",
                 m_impl->config.replay_movie.string().c_str());
  } else if (!m_impl->config.record_movie.empty()) {
    Movie::ControllerTypeArray controllers{};
    Movie::WiimoteEnabledArray wiimotes{};
    // Ports are recorded as GC pads exactly where the runtime attached one, so
    // a two-player match records both sides and a one-player match does not
    // claim a second pad that was never there.
    for (size_t port = 0; port < controllers.size(); ++port) {
      const auto device = Config::Get(Config::GetInfoForSIDevice(static_cast<int>(port)));
      // SIDevice_IsGCController, not equality with SIDEVICE_GC_CONTROLLER: the
      // GC family covers the keyboard, steering wheel, dancemat and the adapter
      // variants too, and an equality test quietly recorded a header with no
      // input in it -- a 256-byte .dtm that looks like a successful recording.
      controllers[port] = SerialInterface::SIDevice_IsGCController(device)
                              ? Movie::ControllerType::GC
                              : Movie::ControllerType::None;
    }
    if (!movie.BeginRecordingInput(controllers, wiimotes)) {
      m_impl->running = false;
      return {RuntimeExitReason::BootFailed,
              RuntimeError{RuntimeErrorCode::InvalidState,
                           "could not start recording a replay"}};
    }
    int ports = 0;
    for (const auto c : controllers)
      ports += c == Movie::ControllerType::GC ? 1 : 0;
    RecompMenu::SetActiveReplay(m_impl->config.record_movie.filename().string());
    std::fprintf(stderr, "[replay] recording %d pad(s) to %s\n", ports,
                 m_impl->config.record_movie.string().c_str());
  }

  m_impl->state_hook =
      Core::AddOnStateChangedCallback([this](Core::State state) {
        // Written on the STOPPING edge. Core.cpp's EmuThread holds a ScopeGuard
        // that calls Movie::Shutdown(), which clears the recorded input, and
        // that runs before control returns from the platform main loop -- so a
        // save afterwards wrote a valid 256-byte header with no input in it and
        // looked like it had worked.
        if (state == Core::State::Stopping && !m_impl->config.record_movie.empty()) {
          auto& m = Core::System::GetInstance().GetMovie();
          if (m.IsRecordingInput()) {
            m.SaveRecording(m_impl->config.record_movie.string());
            // Stamp the guest-timing class this was recorded under, so playing
            // it on a build with different timing can warn instead of silently
            // replaying a different match. Written into DTMHeader::reserved2
            // (offset 245), which Dolphin zeroes and never reads.
            {
              const u32 timing =
                  (g_static_recomp_core && g_static_recomp_core->TimingId() != 0) ?
                      g_static_recomp_core->TimingId() :
                      1u;
              std::fstream dtm(m_impl->config.record_movie,
                               std::ios::binary | std::ios::in | std::ios::out);
              const char marker[3] = {'R', 'O', static_cast<char>(timing & 0xFFu)};
              if (dtm.seekp(245))
                dtm.write(marker, 3);
            }
            std::fprintf(stderr, "[replay] saved %s\n",
                         m_impl->config.record_movie.string().c_str());
          }
        }
        if (state == Core::State::Running)
          m_impl->reached_running = true;
        // Once the core runs, compare the replay's timing class with the loaded
        // module's. A mismatch still plays -- the pads are identical -- but the
        // match will not unfold the same, so say so.
        if (state == Core::State::Running && m_impl->replay_timing_id != 0 &&
            !m_impl->replay_timing_checked) {
          m_impl->replay_timing_checked = true;
          const u32 current = g_static_recomp_core ? g_static_recomp_core->TimingId() : 0u;
          if (current != 0 && current != m_impl->replay_timing_id) {
            std::fprintf(stderr,
                         "[replay] WARNING: recorded under guest timing %u, this build uses %u; "
                         "the match will not play back the same\n",
                         m_impl->replay_timing_id, current);
            OSD::AddMessage("This replay was recorded on a different build and will not play "
                            "back the same match.",
                            10000);
          }
        }
        if (state == Core::State::Uninitialized && m_impl->platform)
          m_impl->platform->Stop();
      });
  m_impl->reached_running = false;
  if (!BootManager::BootCore(Core::System::GetInstance(), std::move(boot),
                             m_impl->platform->GetWindowSystemInfo())) {
    m_impl->running = false;
    return {RuntimeExitReason::BootFailed,
            RuntimeError{RuntimeErrorCode::BootFailed,
                         "Dolphin could not boot sys/main.dol"}};
  }
  m_impl->booted = true;
  // Continue-where-you-left-off (menu System > Auto-Resume). Headless runs are
  // benchmarks/verification; loading a state there would corrupt them.
  if (!m_impl->config.headless)
    RecompMenu::ScheduleAutoResumeLoad();
  std::jthread title_thread;
  if (!m_impl->config.headless && m_impl->config.show_fps_in_title)
    title_thread = StartTitleThread();
  m_impl->platform->MainLoop();
  title_thread.request_stop();
  if (title_thread.joinable())
    title_thread.join();
  m_impl->platform->SaveWindowGeometry();
  Core::Stop(Core::System::GetInstance());
  Core::Shutdown(Core::System::GetInstance());
  m_impl->booted = false;
  m_impl->running = false;
  // The video backend failing (RingOut#16: no Vulkan swap chain) stops the core
  // before it ever runs. Report that as a failed boot, not a normal quit.
  if (!m_impl->reached_running)
    return {RuntimeExitReason::BootFailed,
            RuntimeError{RuntimeErrorCode::BootFailed,
                         "the emulator stopped before the game started (see the [alert] lines "
                         "above; a video backend failure is the usual cause)"}};
  return {};
}

void Runtime::RequestStop() {
  if (m_impl && m_impl->platform)
    m_impl->platform->RequestShutdown();
}

std::optional<RuntimeError> Runtime::Pause() {
  if (!m_impl->running)
    return RuntimeError{RuntimeErrorCode::InvalidState,
                        "runtime is not running"};
  Core::SetState(Core::System::GetInstance(), Core::State::Paused);
  return {};
}

std::optional<RuntimeError> Runtime::Resume() {
  if (!m_impl->running)
    return RuntimeError{RuntimeErrorCode::InvalidState,
                        "runtime is not running"};
  Core::SetState(Core::System::GetInstance(), Core::State::Running);
  return {};
}

const RuntimeConfig &Runtime::GetConfig() const { return m_impl->config; }
const GameMetadata &Runtime::GetGameMetadata() const {
  return m_impl->metadata;
}
const std::string &Runtime::GetWindowTitle() const { return m_impl->title; }
} // namespace moderngekko
