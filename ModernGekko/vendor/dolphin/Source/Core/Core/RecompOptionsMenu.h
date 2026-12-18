// Copyright 2026 RingOut contributors
// SPDX-License-Identifier: GPL-2.0-or-later

#pragma once

// The in-game Video Settings page (US disc only).
//
// "Video Settings" is a 4th item in the game's Display Settings list. It carries Screen
// Ratio's action, so picking it opens the Screen Ratio screen (0x1D); the hook on the game's
// screen setter (kSetScreenPc, r3 = new screen) sees that the Display list's cursor was on our
// item and points that screen's element list at our rows instead. Leaving the screen puts the
// game's list back and applies the rows the player changed.
//
// Everything is checked before it is written (kCheckedWords): another build of the game gets
// no writes at all. Nothing is written while netplay or a replay is running. Notes:
// docs/superpowers/notes/2026-12-13-options-menu-us.md. No Dolphin dependencies.

#include <algorithm>
#include <cstdint>
#include <cstring>
#include <array>
#include <functional>
#include <optional>
#include <string>
#include <vector>

#include "RecompOptionsMenuUS.h"
#include "RecompOptionsPages.h"

namespace RecompOptionsMenu
{
struct Memory
{
  std::function<std::uint32_t(std::uint32_t)> read32;
  std::function<void(std::uint32_t, std::uint32_t)> write32;
};

// What a page shows and what leaving it does: RecompMenu::PageRows/QueuePageApply in the
// runtime, fakes in the test.
struct PageSource
{
  std::function<std::vector<RecompOptionsPages::RowSpec>()> current;
  std::function<void(const std::vector<int>& opened, const std::vector<int>& closed)> apply;
};
struct Rows
{
  PageSource video;
  PageSource audio;
  // The game's own Screen Ratio page: is widescreen locked off by 4:3 (WidescreenBlockedBy43),
  // and what the player left it on (true = WIDE), for RingOut's widescreen setting.
  std::function<bool()> widescreen_blocked;
  std::function<void(bool wide)> game_ratio_closed;
};

namespace US = RecompOptionsMenuUS;

// Layout inside the free RAM: the new Display list, its label and the entry bank; the pause
// list copy and our two page structs; the Sound list copy; then the open page's rows (only one
// of our pages is ever up, so Video and Audio share kPageBase).
constexpr std::uint32_t kListAddr = US::kFreeRamBase;
constexpr std::uint32_t kLabelAddr = kListAddr + (US::kDisplayListEntries + 2) * US::kListEntryStride;
// A pause list copy: the longest list, our two items and the end element.
constexpr std::uint32_t kPauseListAddr = US::kFreeRamBase + 0x200;
constexpr std::uint32_t kPauseListSize = (US::kPauseListMaxElements + 3) * US::kElementStride;
constexpr std::uint32_t kPauseStructAddr = kPauseListAddr + kPauseListSize;  // Video, from the pause
constexpr std::uint32_t kAudioStructAddr = kPauseStructAddr + US::kPageStructSize;  // Audio, both ways
// The Sound Settings list copy: the game's elements, our item before EXIT, the end element.
constexpr std::uint32_t kSoundListAddr = kAudioStructAddr + US::kPageStructSize;
// Shared with QUIT GAME's pause main copy (below), so sized for the longer of the two.
constexpr std::uint32_t kSoundListSize =
    std::max(US::kSoundListElements, US::kPauseMainMaxElements) * US::kElementStride + 2 * US::kElementStride;
constexpr std::uint32_t kPageBase = kSoundListAddr + kSoundListSize;
// MODE SELECT's EXIT GAME, kept for the whole session just before the free RAM window, in the
// same unused buffer tail (US::kModeSelectRamBase): the moved Arcade list, the one-item QUIT GAME
// level and the two labels. The page area keeps the whole window.
constexpr std::uint32_t kModeSelectSize = 0x140;
constexpr std::uint32_t kPageEnd = US::kFreeRamBase + US::kFreeRamSize;
constexpr std::uint32_t kModeSelectBase = US::kFreeRamBase - kModeSelectSize;
static_assert(kModeSelectBase >= US::kModeSelectRamBase, "MODE SELECT block inside the checked range");
constexpr std::uint32_t kArcadeCopyAddr = kModeSelectBase;
constexpr std::uint32_t kQuitLevelListAddr = kArcadeCopyAddr + US::kArcadeListBytes;
constexpr std::uint32_t kExitLabelAddr = kQuitLevelListAddr + 2 * US::kModeEntryStride;
constexpr std::uint32_t kQuitLabelAddr = kExitLabelAddr + 16;
static_assert(kQuitLabelAddr + 16 <= US::kFreeRamBase, "MODE SELECT block ends where free RAM starts");
// Actions of 11 and up start a mode, so the game shows no submenu for them; neither is ever acted
// on: EXIT GAME's press borrows the Options slot, QUIT GAME's press is taken from the game.
constexpr std::uint32_t kModeExitAction = 0x3F;
constexpr std::uint32_t kModeQuitAction = 0x3E;
constexpr const char* kExitItemLabel = "Exit Game";
// QUIT GAME: a pause main page's list copy shares the Sound slot (Sound Settings is screen 0x1E,
// the pause is in fights: never both); two words of ours just before the pause list record the
// patched main page and its original list, so a savestate brings them back with the copy. The
// confirm page and its dummy YES target sit at kPageBase (never up with a Video/Audio page).
constexpr std::uint32_t kQuitListAddr = kSoundListAddr;
constexpr std::uint32_t kQuitMainWord = kPauseListAddr - 8;
constexpr std::uint32_t kQuitOriginalWord = kPauseListAddr - 4;
constexpr std::uint32_t kConfirmStructAddr = kPageBase;
constexpr std::uint32_t kConfirmListAddr = kConfirmStructAddr + US::kPageStructSize;
constexpr std::uint32_t kQuitStructAddr =
    kConfirmListAddr + (US::kConfirmElements + 1) * US::kElementStride;
static_assert((US::kPauseMainMaxElements + 2) * US::kElementStride <= kSoundListSize,
              "a pause main list copy fits the Sound slot");
// While our confirm is up, the game's question text in bank 2 holds ours; its original bytes wait
// here (in RAM, so a savestate taken with the confirm up can still give them back): a magic word,
// the text's address, its length with the NUL, then the bytes.
constexpr std::uint32_t kQuestionSaveAddr = kQuitStructAddr + US::kPageStructSize;
constexpr std::uint32_t kQuestionSaveMagic = 0x51534156;  // "QSAV"
constexpr std::uint32_t kQuestionMaxBytes = 64;
static_assert(kQuestionSaveAddr + 12 + kQuestionMaxBytes <= kPageEnd,
              "the confirm page and the saved question fit the free RAM");
constexpr const char* kEntryLabel = "Video Settings";
constexpr std::uint32_t kEntryCursor = US::kDisplayListEntries;  // the 4th item
constexpr const char* kPageTitle = "Video Settings";
constexpr const char* kEntryHelp = "Resolution, anti-aliasing and other video options.";
constexpr const char* kLockedHelp = "Locked: Aspect Ratio is 4:3 in Video Settings.";
constexpr const char* kPauseItemLabel = "Video Settings";
constexpr const char* kAudioTitle = "Audio Settings";
constexpr const char* kSoundTitleText = "Sound Settings";  // the game's title object on screen 0x1E
constexpr const char* kAudioHelp = "Volume, latency and other sound options.";
constexpr const char* kAudioItemLabel = "Audio Settings";
constexpr const char* kQuitItemLabel = "Quit Game";
constexpr const char* kQuitTitle = "Quit Game";
constexpr const char* kQuitHelp = "Close the game.";
constexpr const char* kQuitQuestion = "Quit the game?";
// The entry bank's texts, ids 1-5: Video entry help, locked help, Video item label, Audio
// item help, Audio item label.
inline std::vector<std::string> EntryTexts()
{
  return {kEntryHelp,      kLockedHelp, kPauseItemLabel, kAudioHelp,
          kAudioItemLabel, kQuitItemLabel, kQuitTitle,    kQuitHelp};
}

// Which of our pages is up.
enum class OpenPage
{
  None,
  Video,
  Audio,
  Quit,  // the QUIT GAME confirm, from the fight pause
};
constexpr std::uint32_t kEntryBankAddr = (kLabelAddr + 15 + 1 + 3) & ~3u;  // after the label

constexpr std::uint32_t kRowHelpOffset = 0x44;  // a row's help line 1 message id

class State
{
public:
  // The screen setter was called. `game_id` is the disc's; `locked` is true under netplay or
  // a replay. Returns true if guest memory was written.
  bool OnSetScreen(const char* game_id, std::uint32_t new_screen, bool locked, const Memory& mem,
                   const Rows& rows)
  {
    if (game_id == nullptr || std::strcmp(game_id, "GRSEAF") != 0 || locked || m_refused)
      return false;
    if (!m_installed && !Install(mem, rows))
      return false;
    // The language can change between screens: our entry's bank goes in the current one.
    const std::uint32_t entry_slot = BankSlot(mem, US::kEntryBank);
    if (!m_open && m_link == OpenPage::None && mem.read32(entry_slot) != kEntryBankAddr)
      mem.write32(entry_slot, kEntryBankAddr);

    const std::uint32_t old_screen = mem.read32(US::kScreenWord);
    // Our linked page closes with its screen: the pause's under any screen change, the Sound
    // page's when Sound Settings itself is left.
    bool wrote = false;
    if (m_link_parent != US::kSoundStruct || new_screen != US::kSoundScreen)
      wrote = CloseLink(mem, rows);
    if (m_sound_patched && new_screen != US::kSoundScreen)
      wrote = RestoreSound(mem) || wrote;
    if (m_open && old_screen == US::kScreenRatioScreen && new_screen != US::kScreenRatioScreen)
    {
      std::vector<int> closed;
      for (const std::uint32_t addr : m_storage)
        closed.push_back(static_cast<int>(mem.read32(addr)));
      mem.write32(US::kScreenRatioElementsPtr, US::kScreenRatioElements);
      mem.write32(US::kScreenRatioStruct, US::kScreenRatioTitle);
      mem.write32(m_page_slot, kEntryBankAddr);
      mem.write32(US::kScreenRatioState, m_saved_state);
      mem.write32(US::kScreenRatioCount, m_saved_count);
      mem.write32(US::kScreenRatioFlags, m_saved_flags);
      m_open = false;
      wrote = true;
      if (rows.video.apply)
        rows.video.apply(m_opened, closed);
    }
    if (m_game_page_open && old_screen == US::kScreenRatioScreen &&
        new_screen != US::kScreenRatioScreen)
    {
      m_game_page_open = false;
      if (m_game_help_swapped)
        mem.write32(US::kScreenRatioRow + kRowHelpOffset, US::kScreenRatioRowHelp);
      m_game_help_swapped = false;
      wrote = true;
      // Only a change made on the page: a toggle from the Escape overlay meanwhile must stand.
      const std::uint32_t value = mem.read32(US::kScreenRatioRow + 8);
      if (rows.game_ratio_closed && value != m_game_value_at_open)
        rows.game_ratio_closed(value != 0);
    }
    if (new_screen == US::kScreenRatioScreen && !m_open && !m_game_page_open &&
        !OurItemPicked(mem))
    {
      m_game_page_open = true;
      m_game_value_at_open = mem.read32(US::kScreenRatioRow + 8);
      if (rows.widescreen_blocked && rows.widescreen_blocked())
      {
        mem.write32(US::kScreenRatioRow + kRowHelpOffset, RecompOptionsPages::MessageId(US::kEntryBank, 2));
        m_game_help_swapped = true;
        wrote = true;
      }
    }
    if (new_screen == US::kScreenRatioScreen && !m_open && OurItemPicked(mem))
    {
      m_game_page_open = false;
      const auto built = BuildRows(mem, rows.video, kPageTitle);
      if (!built)
        return wrote;  // does not fit: leave the game's page alone
      mem.write32(US::kScreenRatioElementsPtr, built->page_addr);
      mem.write32(US::kScreenRatioStruct, built->title_id);
      RewriteTitle(mem, "Screen Ratio", kPageTitle);
      HidePreviews(mem);
      // The game counts our elements afresh, and gets its own count back on close.
      m_saved_state = mem.read32(US::kScreenRatioState);
      m_saved_count = mem.read32(US::kScreenRatioCount);
      m_saved_flags = mem.read32(US::kScreenRatioFlags);
      mem.write32(US::kScreenRatioState, 0);
      mem.write32(US::kScreenRatioCount, 0);
      mem.write32(US::kScreenRatioFlags, m_saved_flags & ~US::kCountedBit);
      m_open = true;
      wrote = true;
    }
    return wrote;
  }

  // The menu engine's page setter was called (the fight pause, and every Options screen's
  // first page): menu object, new page struct.
  bool OnSetPage(const char* game_id, std::uint32_t menu, std::uint32_t new_page, bool locked,
                 const Memory& mem, const Rows& rows)
  {
    if (game_id == nullptr || std::strcmp(game_id, "GRSEAF") != 0 || m_refused)
      return false;
    const int mode = PauseMode(new_page);
    if (locked)
    {
      const bool restored = RestoreQuestion(mem);  // a state brought our confirm in
      // A page patched earlier would show the shared copy, which may hold another mode's list:
      // give it its own back. Derived from RAM alone, so every peer and a replay do the same.
      if (new_page == US::kSoundStruct)
      {
        if (mem.read32(US::kSoundElementsPtr) != kSoundListAddr)
          return restored;
        m_sound_patched = true;
        return RestoreSound(mem) || restored;
      }
      if (const std::uint32_t original = PatchedMainOriginal(mem, new_page))
      {
        PointPage(mem, new_page, original);
        return true;
      }
      if (mode < 0 || mem.read32(new_page + US::kPageElementsOffset) != kPauseListAddr)
        return restored;
      mem.write32(new_page + US::kPageElementsOffset, US::kPauseOptionsLists[mode]);
      mem.write32(new_page + 0x74, 0);
      mem.write32(new_page + 0x88, mem.read32(new_page + 0x88) & ~US::kCountedBit);
      return true;
    }
    if (!m_installed && !Install(mem, rows))
      return false;
    if (new_page == kQuitStructAddr)
    {
      // YES on our confirm (its dummy target is a copy of the confirm, so the frames until the
      // host quits show the same page).
      if (m_link != OpenPage::Quit)
        return false;
      m_quit_requested = true;
      m_link_struct = kQuitStructAddr;
      return false;
    }
    bool wrote = false;
    if (m_link == OpenPage::None || new_page != m_link_struct)
      wrote = CloseLink(mem, rows);

    if (mode >= 0)
      return AddPauseItems(mem, new_page, US::kPauseOptionsLists[mode]) || wrote;
    if (new_page == US::kSoundStruct)
      return AddSoundItem(mem) || wrote;
    if (const std::uint32_t original = MainOriginal(mem, new_page))
      return AddQuitItem(mem, new_page, original) || wrote;
    if (m_link == OpenPage::None && new_page == kConfirmStructAddr)
      return OpenConfirm(mem) || wrote;

    if (m_link == OpenPage::None && new_page == kPauseStructAddr && m_video_parent != 0)
      return OpenLink(mem, rows.video, kPageTitle, OpenPage::Video, kPauseStructAddr,
                      m_video_parent) || wrote;
    if (m_link == OpenPage::None && new_page == kAudioStructAddr && m_audio_parent != 0)
      return OpenLink(mem, rows.audio, kAudioTitle, OpenPage::Audio, kAudioStructAddr,
                      m_audio_parent) || wrote;
    (void)menu;
    return wrote;
  }

  // MODE SELECT was set up (kModeSelectInitPc): EXIT GAME after Options, the top level's
  // cursor max 4 -> 5. Locked (netplay, replays): the game's lists back, from RAM alone.
  bool OnModeSelectInit(const char* game_id, bool locked, const Memory& mem, const Rows& rows)
  {
    if (game_id == nullptr || std::strcmp(game_id, "GRSEAF") != 0 || m_refused)
      return false;
    if (locked)
      return RestoreModeSelect(mem);
    if (!m_installed && !Install(mem, rows))
      return false;
    bool wrote = false;
    const std::uint32_t exit_entry = ExitEntryAddr();
    const std::uint32_t slot0 = mem.read32(US::kModeSelectTable);
    if (slot0 == US::kArcadeList)
    {
      if (mem.read32(exit_entry) != 0)
        return false;  // not the five-entry list we know
      for (std::uint32_t a = 0; a < US::kArcadeListBytes; a += 4)
        mem.write32(kArcadeCopyAddr + a, mem.read32(US::kArcadeList + a));
      mem.write32(US::kModeSelectTable, kArcadeCopyAddr);
      WriteString(mem, kExitLabelAddr, kExitItemLabel);
      WriteString(mem, kQuitLabelAddr, kQuitItemLabel);
      WriteModeEntry(mem, kQuitLevelListAddr, kQuitLabelAddr, kModeQuitAction);
      for (std::uint32_t w = 0; w < 7; ++w)
        mem.write32(kQuitLevelListAddr + US::kModeEntryStride + 4 * w, 0);
      WriteModeEntry(mem, exit_entry, kExitLabelAddr, kModeExitAction);
      for (std::uint32_t w = 0; w < 7; ++w)  // the end, over the old Arcade list's first entry
        mem.write32(US::kArcadeList + 4 * w, 0);
      wrote = true;
    }
    else if (slot0 != kArcadeCopyAddr)
      return false;
    wrote = GiveOptionsSlotBack(mem) || wrote;
    const std::uint32_t top = mem.read32(US::kModeLevels);
    if (mem.read32(US::kModeLevels + 12) == US::kModeSelectList && (top & 0xFFFF) == US::kModeSelectEntries - 1)
    {
      mem.write32(US::kModeLevels, (top & 0xFFFF0000u) | US::kModeSelectEntries);
      wrote = true;
    }
    return wrote;
  }

  // MODE SELECT's input block (kModeSelectInputPc), before the game reads this frame's presses.
  // A confirm on EXIT GAME pushes QUIT GAME through the borrowed Options slot (given back the next
  // frame); a confirm on QUIT GAME is taken from the game and requests the quit. RAM alone.
  bool OnModeSelectInput(const char* game_id, bool locked, const Memory& mem, std::uint32_t r13)
  {
    if (game_id == nullptr || std::strcmp(game_id, "GRSEAF") != 0 || m_refused || locked ||
        mem.read32(US::kModeSelectTable) != kArcadeCopyAddr)
      return false;
    bool wrote = GiveOptionsSlotBack(mem);
    const std::uint32_t buttons = mem.read32(US::kModeButtons);
    if ((buttons & US::kModeConfirmButtons) == 0)
      return wrote;
    const std::uint32_t level = mem.read32(r13 + static_cast<std::uint32_t>(US::kModeLevelIndexR13));
    if (level >= 8)
      return wrote;
    const std::uint32_t level_struct = US::kModeLevels + US::kModeLevelStride * level;
    const std::uint32_t cursor = mem.read32(level_struct + 4) >> 16;
    const std::uint32_t list = mem.read32(level_struct + 12);
    if (level == 0 && list == US::kModeSelectList && cursor == US::kModeSelectEntries)
    {
      mem.write32(ExitEntryAddr() + 4, US::kOptionsSlot << 16);
      mem.write32(US::kModeSelectTable + 4 * US::kOptionsSlot, kQuitLevelListAddr);
      return true;
    }
    if (list == kQuitLevelListAddr && cursor == 0)
    {
      mem.write32(US::kModeButtons, buttons & ~US::kModeConfirmButtons);
      m_quit_requested = true;
      return true;
    }
    return wrote;
  }

  // Once per frame (CPU thread): going back from our pause page pops it without the setter.
  bool OnFrame(const char* game_id, bool locked, const Memory& mem, const Rows& rows)
  {
    if (m_link == OpenPage::None || locked || game_id == nullptr ||
        std::strcmp(game_id, "GRSEAF") != 0)
      return false;
    if ((mem.read32(m_link_struct + US::kPageStateOffset) & US::kPagePoppedBit) == 0)
      return false;
    return CloseLink(mem, rows);
  }

  // A savestate was loaded (CPU thread). The RAM it brought is consistent with itself (our
  // patches, buffers and bank slot were saved together), so our bookkeeping follows it.
  // Writes nothing: replays and rollback hash this RAM.
  void OnStateLoaded(const Memory& mem, const Rows& rows)
  {
    if (m_refused)
      return;
    m_installed = mem.read32(US::kMenuListTable + 4 * US::kDisplayListIndex) == kListAddr;
    Adopt(mem, rows);
  }

  bool Installed() const { return m_installed; }
  // YES on the QUIT GAME confirm since the last call.
  bool QuitRequested()
  {
    const bool requested = m_quit_requested;
    m_quit_requested = false;
    return requested;
  }
  // A page of ours reached from the Options menu (Video via Display Settings, Audio via
  // Sound Settings) / from the fight pause; Page() says which page it is.
  bool Open() const { return m_open || (m_link != OpenPage::None && m_link_parent == US::kSoundStruct); }
  bool PauseOpen() const { return m_link != OpenPage::None && m_link_parent != US::kSoundStruct; }
  OpenPage Page() const { return m_open ? OpenPage::Video : m_link; }

private:
  static int PauseMode(std::uint32_t page)
  {
    const std::uint32_t offset = page - US::kPauseOptionsFirst;
    if (page < US::kPauseOptionsFirst || offset % US::kPauseOptionsStride != 0 ||
        offset / US::kPauseOptionsStride >= US::kPauseOptionsCount)
      return -1;
    return static_cast<int>(offset / US::kPauseOptionsStride);
  }

  // Derives which of our pages is up from guest RAM alone (no writes). Used after a savestate
  // load and at Install, which can meet RAM a state brought in.
  void Adopt(const Memory& mem, const Rows& rows)
  {
    m_open = m_game_page_open = m_game_help_swapped = false;
    m_link = OpenPage::None;
    m_link_struct = m_link_parent = 0;
    if (!m_installed)
      return;
    m_sound_patched = mem.read32(US::kSoundElementsPtr) == kSoundListAddr;
    // Which pages our items were put on, from RAM: an item already showing must open our page.
    m_video_parent = m_audio_parent = 0;
    for (std::uint32_t k = 0; k < US::kPauseOptionsCount; ++k)
    {
      const std::uint32_t page = US::kPauseOptionsFirst + k * US::kPauseOptionsStride;
      if (mem.read32(page + US::kPageElementsOffset) == kPauseListAddr)
        m_video_parent = m_audio_parent = page;
    }
    if (m_sound_patched && mem.read32(US::kScreenWord) == US::kSoundScreen)
      m_audio_parent = US::kSoundStruct;
    const RecompOptionsPages::GuestImage video = Image(mem, rows.video, kPageTitle);
    const RecompOptionsPages::GuestImage audio = Image(mem, rows.audio, kAudioTitle);
    m_page_slot = BankSlot(mem, US::kPageBank);
    const RecompOptionsPages::GuestImage* img = nullptr;
    if (mem.read32(US::kScreenRatioElementsPtr) == video.page_addr)
    {
      // Closing gives the game a fresh page to count (the saved words died with the state).
      m_open = true;
      m_saved_state = 0;
      m_saved_count = 0;
      m_saved_flags = mem.read32(US::kScreenRatioFlags) & ~US::kCountedBit;
      img = &video;
    }
    else
    {
      const auto up = [&](std::uint32_t page_struct, const RecompOptionsPages::GuestImage& i) {
        return mem.read32(m_page_slot) == i.bank_addr &&
               mem.read32(page_struct + US::kPageElementsOffset) == i.page_addr &&
               (mem.read32(page_struct + US::kPageStateOffset) & US::kPagePoppedBit) == 0;
      };
      if (up(kPauseStructAddr, video))
      {
        m_link = OpenPage::Video;
        m_link_struct = kPauseStructAddr;
        m_link_parent = m_video_parent != 0 ? m_video_parent : kPauseStructAddr;
        img = &video;
      }
      else if (up(kAudioStructAddr, audio))
      {
        m_link = OpenPage::Audio;
        m_link_struct = kAudioStructAddr;
        // Under Sound Settings when that screen is up with our item; otherwise the pause.
        m_link_parent = m_audio_parent != 0 ? m_audio_parent : kAudioStructAddr;
        img = &audio;
      }
      else if (ConfirmUp(mem))
      {
        m_link = OpenPage::Quit;
        m_link_struct = kConfirmStructAddr;
        m_link_parent = mem.read32(kQuitMainWord);
      }
    }
    if (img != nullptr)
    {
      m_storage = img->storage_addrs;
      m_opened.clear();
      for (const std::uint32_t addr : m_storage)
        m_opened.push_back(static_cast<int>(mem.read32(addr)));
    }
    if (!m_open && mem.read32(US::kScreenWord) == US::kScreenRatioScreen)
    {
      m_game_page_open = true;
      m_game_value_at_open = mem.read32(US::kScreenRatioRow + 8);
      m_game_help_swapped = mem.read32(US::kScreenRatioRow + kRowHelpOffset) ==
                            RecompOptionsPages::MessageId(US::kEntryBank, 2);
    }
  }

  // A page as BuildRows would lay it out at kPageBase (nothing written).
  static RecompOptionsPages::GuestImage Image(const Memory& mem, const PageSource& source,
                                              const char* title)
  {
    std::vector<RecompOptionsPages::RowSpec> specs =
        source.current ? source.current() : std::vector<RecompOptionsPages::RowSpec>{};
    RecompOptionsPages::RowTemplate row_template{};
    for (std::uint32_t k = 0; k < row_template.size(); ++k)
      row_template[k] = mem.read32(US::kScreenRatioRow + 4 * k);
    return RecompOptionsPages::BuildPage(specs, kPageBase, row_template, title, EntryTexts());
  }

  // Builds our rows at kPageBase and installs the page bank; nullopt if they do not fit.
  std::optional<RecompOptionsPages::GuestImage> BuildRows(const Memory& mem,
                                                          const PageSource& source,
                                                          const char* title)
  {
    RecompOptionsPages::GuestImage img = Image(mem, source, title);
    if (img.bytes.size() > kPageEnd - kPageBase)
      return std::nullopt;
    WriteBytes(mem, img.base, img.bytes);
    m_page_slot = BankSlot(mem, US::kPageBank);
    mem.write32(m_page_slot, img.bank_addr);
    m_storage = img.storage_addrs;
    m_opened.clear();
    for (std::uint32_t addr : m_storage)
      m_opened.push_back(static_cast<int>(mem.read32(addr)));
    return img;
  }

  // Our page struct starts as a copy of the page that links to it (its panel), so the way
  // back is that page; its help line is the linking item's.
  static void CopyStruct(const Memory& mem, std::uint32_t ours, std::uint32_t parent,
                         std::uint32_t help_index)
  {
    for (std::uint32_t k = 0; k < US::kPageStructSize; k += 4)
      mem.write32(ours + k, mem.read32(parent + k));
    mem.write32(ours + US::kPageHelpOffset, RecompOptionsPages::MessageId(US::kEntryBank, help_index));
  }

  static void LinkElement(std::vector<std::uint32_t>& words, std::uint32_t page_struct,
                          std::uint32_t label_index)
  {
    const std::uint32_t item[8] = {US::kElementLink, page_struct,
                                   RecompOptionsPages::MessageId(US::kEntryBank, label_index),
                                   1, 0, 0, 0, 0};
    words.insert(words.end(), item, item + 8);
  }

  static void PointPage(const Memory& mem, std::uint32_t page, std::uint32_t list)
  {
    mem.write32(page + US::kPageElementsOffset, list);
    mem.write32(page + 0x74, 0);
    mem.write32(page + 0x88, mem.read32(page + 0x88) & ~US::kCountedBit);
  }

  // A pause OPTIONS page is being shown: its own elements, then VIDEO SETTINGS and AUDIO
  // SETTINGS, from a copy.
  bool AddPauseItems(const Memory& mem, std::uint32_t page, std::uint32_t original)
  {
    std::uint32_t count = 0;
    while (mem.read32(original + count * US::kElementStride) != US::kElementEnd)
      if (++count > US::kPauseListMaxElements)
        return false;  // longer than any list the disc has: leave it alone
    std::vector<std::uint32_t> words;
    for (std::uint32_t a = original; a < original + count * US::kElementStride; a += 4)
      words.push_back(mem.read32(a));
    LinkElement(words, kPauseStructAddr, 3);
    LinkElement(words, kAudioStructAddr, 5);
    words.push_back(US::kElementEnd);
    words.resize(words.size() + 7, 0);
    for (std::size_t i = 0; i < words.size(); ++i)
      mem.write32(kPauseListAddr + 4 * static_cast<std::uint32_t>(i), words[i]);
    PointPage(mem, page, kPauseListAddr);
    CopyStruct(mem, kPauseStructAddr, page, 1);
    CopyStruct(mem, kAudioStructAddr, page, 4);
    m_video_parent = m_audio_parent = page;
    return true;
  }

  // The game's Sound Settings page is being shown: its elements with AUDIO SETTINGS before
  // EXIT, from a copy of the list as the disc ships it (kCheckedWords pins EXIT and the end).
  bool AddSoundItem(const Memory& mem)
  {
    std::vector<std::uint32_t> words;
    const std::uint32_t exit = US::kSoundElements + US::kSoundExitIndex * US::kElementStride;
    for (std::uint32_t a = US::kSoundElements; a < exit; a += 4)
      words.push_back(mem.read32(a));
    LinkElement(words, kAudioStructAddr, 5);
    for (std::uint32_t a = exit; a < exit + US::kElementStride; a += 4)
      words.push_back(mem.read32(a));
    words.push_back(US::kElementEnd);
    words.resize(words.size() + 7, 0);
    for (std::size_t i = 0; i < words.size(); ++i)
      mem.write32(kSoundListAddr + 4 * static_cast<std::uint32_t>(i), words[i]);
    PointPage(mem, US::kSoundStruct, kSoundListAddr);
    CopyStruct(mem, kAudioStructAddr, US::kSoundStruct, 4);
    m_audio_parent = US::kSoundStruct;
    m_sound_patched = true;
    return true;
  }

  // Leaving Sound Settings: the game's own list, counted afresh next time.
  bool RestoreSound(const Memory& mem)
  {
    if (!m_sound_patched)
      return false;
    PointPage(mem, US::kSoundStruct, US::kSoundElements);
    m_sound_patched = false;
    if (m_audio_parent == US::kSoundStruct)
      m_audio_parent = 0;
    return true;
  }

  // The original list of a pause main page, or 0: a list as the disc ships it, or our copy on
  // the page we recorded (then the recorded original, checked).
  static std::uint32_t MainOriginal(const Memory& mem, std::uint32_t page)
  {
    const std::uint32_t list = mem.read32(page + US::kPageElementsOffset);
    for (const std::uint32_t main : US::kPauseMainLists)
      if (list == main)
        return main;
    return PatchedMainOriginal(mem, page);
  }
  static std::uint32_t PatchedMainOriginal(const Memory& mem, std::uint32_t page)
  {
    if (mem.read32(page + US::kPageElementsOffset) != kQuitListAddr ||
        mem.read32(kQuitMainWord) != page)
      return 0;
    return RecordedOriginal(mem);
  }
  static std::uint32_t RecordedOriginal(const Memory& mem)
  {
    const std::uint32_t original = mem.read32(kQuitOriginalWord);
    for (const std::uint32_t main : US::kPauseMainLists)
      if (original == main)
        return main;
    return 0;
  }

  // A pause main page is being shown: its elements, then QUIT GAME, from a copy.
  static bool AddQuitItem(const Memory& mem, std::uint32_t page, std::uint32_t original)
  {
    std::uint32_t count = 0;
    while (mem.read32(original + count * US::kElementStride) != US::kElementEnd)
      if (++count > US::kPauseMainMaxElements)
        return false;
    std::vector<std::uint32_t> words;
    for (std::uint32_t a = original; a < original + count * US::kElementStride; a += 4)
      words.push_back(mem.read32(a));
    LinkElement(words, kConfirmStructAddr, 6);
    words.push_back(US::kElementEnd);
    words.resize(words.size() + 7, 0);
    for (std::size_t i = 0; i < words.size(); ++i)
      mem.write32(kQuitListAddr + 4 * static_cast<std::uint32_t>(i), words[i]);
    PointPage(mem, page, kQuitListAddr);
    mem.write32(kQuitMainWord, page);
    mem.write32(kQuitOriginalWord, original);
    return true;
  }

  // The game's own EXIT confirm the recorded main list links to, or 0.
  static std::uint32_t GameConfirm(const Memory& mem)
  {
    const std::uint32_t original = RecordedOriginal(mem);
    for (std::uint32_t k = 0; original != 0 && k <= US::kPauseMainMaxElements; ++k)
    {
      const std::uint32_t e = original + k * US::kElementStride;
      if (mem.read32(e) == US::kElementEnd)
        break;
      for (const std::uint32_t confirm : US::kExitConfirmStructs)
        if (mem.read32(e) == US::kElementLink && mem.read32(e + 4) == confirm)
          return confirm;
    }
    return 0;
  }

  // QUIT GAME was picked: a copy of the game's EXIT confirm whose YES opens our dummy struct.
  bool OpenConfirm(const Memory& mem)
  {
    const std::uint32_t game = GameConfirm(mem);
    if (game == 0)
      return false;
    const std::uint32_t list = mem.read32(game + US::kPageElementsOffset);
    for (std::uint32_t k = 0; k < US::kPageStructSize; k += 4)
      mem.write32(kConfirmStructAddr + k, mem.read32(game + k));
    mem.write32(kConfirmStructAddr, RecompOptionsPages::MessageId(US::kEntryBank, 7));
    mem.write32(kConfirmStructAddr + US::kPageHelpOffset,
                RecompOptionsPages::MessageId(US::kEntryBank, 8));
    mem.write32(kConfirmStructAddr + US::kPageStateOffset, 0);
    for (std::uint32_t k = 0; k < US::kConfirmElements * US::kElementStride; k += 4)
      mem.write32(kConfirmListAddr + k, mem.read32(list + k));
    const std::uint32_t yes = kConfirmListAddr + US::kConfirmYesIndex * US::kElementStride;
    const std::uint32_t yes_text = mem.read32(yes + 8);
    const std::uint32_t item[8] = {US::kElementLink, kQuitStructAddr, yes_text, 1, 0, 0, 0, 0};
    for (std::uint32_t k = 0; k < 8; ++k)
      mem.write32(yes + 4 * k, item[k]);
    const std::uint32_t end = kConfirmListAddr + US::kConfirmElements * US::kElementStride;
    mem.write32(end, US::kElementEnd);
    for (std::uint32_t k = 4; k < US::kElementStride; k += 4)
      mem.write32(end + k, 0);
    PointPage(mem, kConfirmStructAddr, kConfirmListAddr);
    for (std::uint32_t k = 0; k < US::kPageStructSize; k += 4)
      mem.write32(kQuitStructAddr + k, mem.read32(kConfirmStructAddr + k));
    PatchQuestion(mem);
    m_link = OpenPage::Quit;
    m_link_struct = kConfirmStructAddr;
    m_link_parent = mem.read32(kQuitMainWord);
    return true;
  }

  static constexpr std::uint32_t ExitEntryAddr()
  {
    return US::kModeSelectList + US::kModeSelectEntries * US::kModeEntryStride;
  }
  static void WriteModeEntry(const Memory& mem, std::uint32_t at, std::uint32_t label, std::uint32_t action)
  {
    const std::uint32_t e[7] = {label, action << 16, RecompOptionsPages::MessageId(US::kEntryBank, 8), 0,
                                0x10000, US::kModeAlwaysVisible, 0};
    for (std::uint32_t w = 0; w < 7; ++w)
      mem.write32(at + 4 * w, e[w]);
  }
  static void WriteString(const Memory& mem, std::uint32_t at, const char* text)
  {
    std::vector<std::uint8_t> bytes(text, text + std::strlen(text) + 1);
    WriteBytes(mem, at, bytes);
  }
  // EXIT GAME's press borrowed the Options slot for the game's push: once that has run, both back.
  static bool GiveOptionsSlotBack(const Memory& mem)
  {
    if (mem.read32(US::kModeSelectTable + 4 * US::kOptionsSlot) != kQuitLevelListAddr)
      return false;
    mem.write32(US::kModeSelectTable + 4 * US::kOptionsSlot, US::kOptionsList);
    if (mem.read32(US::kModeSelectTable) == kArcadeCopyAddr)
      mem.write32(ExitEntryAddr() + 4, kModeExitAction << 16);
    return true;
  }
  // The game's MODE SELECT lists back (a locked session met a patched RAM): RAM alone.
  static bool RestoreModeSelect(const Memory& mem)
  {
    if (mem.read32(US::kModeSelectTable) != kArcadeCopyAddr)
      return false;
    GiveOptionsSlotBack(mem);
    for (std::uint32_t w = 0; w < 7; ++w)
      mem.write32(ExitEntryAddr() + 4 * w, 0);
    for (std::uint32_t a = 0; a < US::kArcadeListBytes; a += 4)
      mem.write32(US::kArcadeList + a, mem.read32(kArcadeCopyAddr + a));
    mem.write32(US::kModeSelectTable, US::kArcadeList);
    if (mem.read32(US::kModeLevels + 12) == US::kModeSelectList)
    {
      const std::uint32_t top = mem.read32(US::kModeLevels);
      if ((top & 0xFFFF) == US::kModeSelectEntries)
        mem.write32(US::kModeLevels, (top & 0xFFFF0000u) | (US::kModeSelectEntries - 1));
      const std::uint32_t cur = mem.read32(US::kModeLevels + 4);
      if ((cur >> 16) == US::kModeSelectEntries)
        mem.write32(US::kModeLevels + 4, (cur & 0xFFFFu) | ((US::kModeSelectEntries - 1) << 16));
    }
    return true;
  }

  static std::uint8_t ReadByte(const Memory& mem, std::uint32_t a)
  {
    return static_cast<std::uint8_t>(mem.read32(a & ~3u) >> (8 * (3 - (a & 3))));
  }
  static void WriteByte(const Memory& mem, std::uint32_t a, std::uint8_t v)
  {
    const std::uint32_t shift = 8 * (3 - (a & 3));
    mem.write32(a & ~3u, (mem.read32(a & ~3u) & ~(0xFFu << shift)) | (std::uint32_t{v} << shift));
  }
  static std::uint32_t ReadLE32(const Memory& mem, std::uint32_t a)
  {
    return std::uint32_t{ReadByte(mem, a)} | std::uint32_t{ReadByte(mem, a + 1)} << 8 |
           std::uint32_t{ReadByte(mem, a + 2)} << 16 | std::uint32_t{ReadByte(mem, a + 3)} << 24;
  }

  // Our question over the game's, in place, its bytes saved first. Left alone (the game's text
  // shows) if anything does not look as expected or the game's text is shorter than ours.
  static void PatchQuestion(const Memory& mem)
  {
    if (mem.read32(kQuestionSaveAddr) == kQuestionSaveMagic)
      return;  // already ours (reopened before a close was seen)
    const std::uint32_t bank = mem.read32(BankSlot(mem, US::kConfirmQuestionId >> 24));
    const std::uint32_t index = US::kConfirmQuestionId & 0xFFFFFF;
    if ((bank >> 24) != 0x80)
      return;
    const std::uint32_t count = ReadLE32(mem, bank + 4);
    if (index < 1 || index > count || count > 0x4000)
      return;
    const std::uint32_t text = bank + 8 + 4 * count + ReadLE32(mem, bank + 8 + 4 * (index - 1));
    std::uint32_t len = 0;
    while (len < kQuestionMaxBytes && ReadByte(mem, text + len) != 0)
      ++len;
    const std::uint32_t ours = static_cast<std::uint32_t>(std::strlen(kQuitQuestion));
    if (len == kQuestionMaxBytes || len < ours)
      return;
    mem.write32(kQuestionSaveAddr + 4, text);
    mem.write32(kQuestionSaveAddr + 8, len + 1);
    for (std::uint32_t k = 0; k <= len; ++k)
      WriteByte(mem, kQuestionSaveAddr + 12 + k, ReadByte(mem, text + k));
    mem.write32(kQuestionSaveAddr, kQuestionSaveMagic);
    for (std::uint32_t k = 0; k <= ours; ++k)
      WriteByte(mem, text + k, k < ours ? static_cast<std::uint8_t>(kQuitQuestion[k]) : 0);
  }

  // The game's question back, from RAM alone (so after a savestate too); false if none was saved.
  static bool RestoreQuestion(const Memory& mem)
  {
    if (mem.read32(kQuestionSaveAddr) != kQuestionSaveMagic)
      return false;
    const std::uint32_t text = mem.read32(kQuestionSaveAddr + 4);
    const std::uint32_t n = mem.read32(kQuestionSaveAddr + 8);
    for (std::uint32_t k = 0; k < n && k <= kQuestionMaxBytes; ++k)
      WriteByte(mem, text + k, ReadByte(mem, kQuestionSaveAddr + 12 + k));
    mem.write32(kQuestionSaveAddr, 0);
    return true;
  }

  // Our confirm is up (RAM alone): built, its YES ours, not popped, a recorded main list.
  static bool ConfirmUp(const Memory& mem)
  {
    return RecordedOriginal(mem) != 0 &&
           mem.read32(kConfirmStructAddr + US::kPageElementsOffset) == kConfirmListAddr &&
           mem.read32(kConfirmListAddr + US::kConfirmYesIndex * US::kElementStride + 4) ==
               kQuitStructAddr &&
           (mem.read32(kConfirmStructAddr + US::kPageStateOffset) & US::kPagePoppedBit) == 0;
  }

  // One of our page structs was pushed: fill it with the page's rows.
  bool OpenLink(const Memory& mem, const PageSource& source, const char* title, OpenPage page,
                std::uint32_t page_struct, std::uint32_t parent)
  {
    const auto built = BuildRows(mem, source, title);
    if (!built)
      return false;
    mem.write32(page_struct + US::kPageElementsOffset, built->page_addr);
    mem.write32(page_struct, built->title_id);
    mem.write32(page_struct + 0x04, 0);
    mem.write32(page_struct + 0x74, 0);
    mem.write32(page_struct + 0x88, mem.read32(page_struct + 0x88) & ~US::kCountedBit);
    m_link = page;
    m_link_struct = page_struct;
    m_link_parent = parent;
    if (parent == US::kSoundStruct)  // the screen's title object stays up under our page
      RewriteTitle(mem, kSoundTitleText, title);
    return true;
  }

  // Leaving our linked page (back, or the pause or screen closed under it): apply and remove
  // the bank.
  bool CloseLink(const Memory& mem, const Rows& rows)
  {
    if (m_link == OpenPage::None)
      return false;
    if (m_link == OpenPage::Quit)
    {
      RestoreQuestion(mem);
      m_link = OpenPage::None;
      m_link_struct = m_link_parent = 0;
      return false;
    }
    std::vector<int> closed;
    for (const std::uint32_t addr : m_storage)
      closed.push_back(static_cast<int>(mem.read32(addr)));
    mem.write32(m_page_slot, kEntryBankAddr);
    const PageSource& source = m_link == OpenPage::Audio ? rows.audio : rows.video;
    if (m_link_parent == US::kSoundStruct)
      RewriteTitle(mem, kAudioTitle, kSoundTitleText);
    m_link = OpenPage::None;
    m_link_struct = m_link_parent = 0;
    if (source.apply)
      source.apply(m_opened, closed);
    return true;
  }

  // The disc's value, or the one we write there: a savestate or Auto-Resume made after Install
  // brings our patches back before Install has run in this session.
  static std::uint32_t OurValue(std::uint32_t addr)
  {
    if (addr == US::kMenuListTable + 4 * US::kDisplayListIndex)
      return kListAddr;
    if (addr == US::kPauseOptionsFirst + US::kPageElementsOffset)
      return kPauseListAddr;
    if (addr == US::kScreenRatioElementsPtr)
      return kPageBase;
    if (addr == US::kSoundElementsPtr)
      return kSoundListAddr;
    if (addr == US::kModeSelectTable)
      return kArcadeCopyAddr;
    if (addr == US::kModeSelectTable + 4 * US::kOptionsSlot)
      return kQuitLevelListAddr;
    if (addr == US::kModeSelectList + US::kModeSelectEntries * US::kModeEntryStride)
      return kExitLabelAddr;
    if (addr == US::kScreenRatioStruct)
      return RecompOptionsPages::MessageId(US::kPageBank,
                                           static_cast<std::uint32_t>(EntryTexts().size() + 1));
    return 0;
  }

  static bool Matches(const Memory& mem)
  {
    for (const auto& w : US::kCheckedWords)
    {
      const std::uint32_t v = mem.read32(w.addr);
      const std::uint32_t ours = OurValue(w.addr);
      if (v != w.value && (ours == 0 || v != ours))
        return false;
    }
    return true;
  }

  // See kTitleTextVtable. Only an object whose text is exactly `from`, and only if there is
  // one: anything else is left as the game made it.
  static void RewriteTitle(const Memory& mem, const char* from, const char* to)
  {
    const std::size_t len = std::strlen(from);
    std::uint32_t found = 0, count = 0;
    for (std::uint32_t a = US::kTitleScanBase; a < US::kTitleScanBase + US::kTitleScanSize; a += 4)
    {
      if (mem.read32(a) != US::kTitleTextVtable)
        continue;
      const std::uint32_t text = a - US::kTitleVtableOffset + US::kTitleTextOffset;
      bool same = true;
      for (std::uint32_t k = 0; k <= len && same; k += 4)  // the NUL included
      {
        std::uint32_t want = 0;
        for (std::uint32_t b = 0; b < 4; ++b)
          want = (want << 8) | (k + b < len ? static_cast<std::uint8_t>(from[k + b]) : 0);
        same = mem.read32(text + k) == want;
      }
      if (same)
      {
        found = text;
        ++count;
      }
    }
    if (count != 1)
      return;
    std::vector<std::uint8_t> bytes(to, to + std::strlen(to));
    bytes.resize(US::kTitleTextCapacity, 0);
    WriteBytes(mem, found, bytes);
  }

  static bool InRam(std::uint32_t a) { return a >= 0x80000000u && a < 0x81800000u && a % 4 == 0; }

  // See kPreviewPageVtable. Only with exactly one page object whose sprite pointers look
  // like pointers; otherwise the pictures stay.
  static void HidePreviews(const Memory& mem)
  {
    std::uint32_t page = 0, count = 0;
    for (std::uint32_t a = US::kTitleScanBase; a < US::kTitleScanBase + US::kTitleScanSize; a += 4)
    {
      if (mem.read32(a) != US::kPreviewPageVtable)
        continue;
      const std::uint32_t base = a - US::kTitleVtableOffset;
      bool ok = true;
      for (const std::uint32_t off : US::kPreviewSprites)
      {
        const std::uint32_t sprite = mem.read32(base + off);
        ok = ok && InRam(sprite) && InRam(mem.read32(sprite + US::kPreviewSpriteChild));
      }
      if (ok)
      {
        page = base;
        ++count;
      }
    }
    if (count != 1)
      return;
    mem.write32(page + US::kPreviewPageState, 1);
    for (const std::uint32_t off : US::kPreviewSprites)
    {
      const std::uint32_t child = mem.read32(mem.read32(page + off) + US::kPreviewSpriteChild);
      mem.write32(child + US::kPreviewShowWord, mem.read32(child + US::kPreviewShowWord) & 0x00FFFFFFu);
    }
  }

  static std::uint32_t BankSlot(const Memory& mem, std::uint32_t bank)
  {
    const std::uint32_t language = mem.read32(US::kMessageLanguage);
    return US::kMessageBanks + US::kMessageBankStride * language + 4 * bank;
  }

  static void WriteBytes(const Memory& mem, std::uint32_t base, const std::vector<std::uint8_t>& bytes)
  {
    for (std::size_t o = 0; o + 3 < bytes.size() + 3; o += 4)
    {
      std::uint32_t v = 0;
      for (std::size_t b = 0; b < 4; ++b)
        v = (v << 8) | (o + b < bytes.size() ? bytes[o + b] : 0);
      mem.write32(base + static_cast<std::uint32_t>(o), v);
    }
  }

  bool Install(const Memory& mem, const Rows& rows)
  {
    if (!Matches(mem))
    {
      m_refused = true;  // another build: never write, never check again
      return false;
    }
    // The game's three entries, then ours (Screen Ratio's action, Display Settings' help),
    // then the zero terminator.
    for (std::uint32_t i = 0; i < US::kDisplayListEntries * US::kListEntryStride; i += 4)
      mem.write32(kListAddr + i, mem.read32(US::kDisplayList + i));
    const std::uint32_t ours = kListAddr + US::kDisplayListEntries * US::kListEntryStride;
    for (std::uint32_t k = 0; k < US::kListEntryStride; k += 4)
      mem.write32(ours + k, mem.read32(US::kScreenRatioEntry + k));
    mem.write32(ours, kLabelAddr);
    mem.write32(ours + 8, RecompOptionsPages::MessageId(US::kEntryBank, 1));
    for (std::uint32_t k = 0; k < US::kListEntryStride; k += 4)
      mem.write32(ours + US::kListEntryStride + k, 0);
    const std::string label = kEntryLabel;
    std::vector<std::uint8_t> bytes(label.begin(), label.end());
    bytes.push_back(0);
    WriteBytes(mem, kLabelAddr, bytes);
    WriteBytes(mem, kEntryBankAddr,
               RecompOptionsPages::BuildBank(EntryTexts(), kEntryBankAddr));
    mem.write32(US::kMenuListTable + 4 * US::kDisplayListIndex, kListAddr);
    m_installed = true;
    Adopt(mem, rows);  // RAM a state brought in may have one of our pages up
    return true;
  }

  static bool OurItemPicked(const Memory& mem)
  {
    return mem.read32(US::kLevel2List) == kListAddr &&
           (mem.read32(US::kLevel2Cursor) >> 16) == kEntryCursor;
  }

  bool m_installed = false;
  bool m_refused = false;
  bool m_open = false;
  std::vector<std::uint32_t> m_storage;
  std::vector<int> m_opened;
  std::uint32_t m_page_slot = 0;
  OpenPage m_link = OpenPage::None;  // a page pushed through one of our link items
  std::uint32_t m_link_struct = 0, m_link_parent = 0;
  std::uint32_t m_video_parent = 0, m_audio_parent = 0;  // the page our items were last put on
  bool m_sound_patched = false;
  bool m_quit_requested = false;
  bool m_game_page_open = false;
  bool m_game_help_swapped = false;
  std::uint32_t m_game_value_at_open = 0;
  std::uint32_t m_saved_state = 0, m_saved_count = 0, m_saved_flags = 0;
};
}  // namespace RecompOptionsMenu
