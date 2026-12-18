// Copyright 2026 RingOut contributors
// SPDX-License-Identifier: GPL-2.0-or-later

#pragma once

// Soul Calibur II US (GRSEAF): the guest addresses the in-game Video Settings page relies on.
// How each was found is in docs/superpowers/notes/2026-12-13-options-menu-us.md. Every word
// in kCheckedWords is compared with RAM before anything is written; a mismatch writes nothing.

#include <array>
#include <cstdint>

namespace RecompOptionsMenuUS
{
struct CheckedWord
{
  std::uint32_t addr, value;
};

// Menu lists: pointer table, one list per menu; a list entry is 7 words, zero-terminated.
constexpr std::uint32_t kMenuListTable = 0x80290798;
constexpr std::uint32_t kDisplayListIndex = 9;               // Adjust Display, Brightness, Screen Ratio
constexpr std::uint32_t kDisplayList = 0x8024FFE4;           // .rodata, 3 entries + terminator
constexpr std::uint32_t kDisplayListEntries = 3;
constexpr std::uint32_t kListEntryStride = 28;
constexpr std::uint32_t kScreenRatioEntry = kDisplayList + 2 * kListEntryStride;

// Menu stack: 16 bytes per level {?, cursor << 16, ?, list ptr}. Level 2 is the Display list.
constexpr std::uint32_t kLevel2Cursor = 0x803F4724;          // halfword
constexpr std::uint32_t kLevel2List = 0x803F472C;

// Screens: fn_801325E0(r3 = new screen id) sets the current screen word; Screen Ratio is 0x1D.
constexpr std::uint32_t kSetScreenPc = 0x801325E0;
constexpr std::uint32_t kScreenWord = 0x80401C88;
constexpr std::uint32_t kScreenRatioScreen = 0x1D;
constexpr std::uint32_t kScreenRatioStruct = 0x80281530;
constexpr std::uint32_t kScreenRatioElementsPtr = 0x802815A0;  // -> kScreenRatioElements
constexpr std::uint32_t kScreenRatioElements = 0x802814D0;
constexpr std::uint32_t kElementStride = 0x20;               // {type, ptr, word2, 1, 0, 0, 0, 0}
constexpr std::uint32_t kElementRow = 0x0C, kElementItem = 0x09, kElementEnd = 0x0F;
constexpr std::uint32_t kExitItem = 0x802814B0;              // the page's EXIT item

// Row record: 0x58 bytes. Screen Ratio's is the template.
constexpr std::uint32_t kRowStride = 0x58;
constexpr std::uint32_t kScreenRatioRow = 0x80287A48;
constexpr std::uint32_t kScreenRatioStorage = 0x804604B8;

// Free RAM: the tail of the 128 KiB buffer lbl_803BF330, never written over the arcade route
// (9000 frames, boot to fight) or the Options route (watch, 2026-12-13).
constexpr std::uint32_t kFreeRamBase = 0x803DD330;
constexpr std::uint32_t kFreeRamSize = 0x2000;
// MODE SELECT's block sits just below kFreeRamBase, still in the buffer's unused tail (the buffer
// is used to ~+0x5034; this is +0x1DEC0). Watched on the Deck 2026-12-17: no game store.
constexpr std::uint32_t kModeSelectRamBase = kFreeRamBase - 0x140;

// The page panel shows about 15 rows; the font draws capitals only.
constexpr std::uint32_t kMaxVisibleRows = 14;  // plus EXIT
constexpr std::uint32_t kRowValueMaxChars = 12;

// Message text. An id is (bank << 24) | index; fn_801800AC looks the bank up in a 15-slot
// table per language (kMessageBanks + kMessageBankStride * language) and fn_80180950 reads the
// bank file: count at +4 and offsets from +8 (both little-endian, index 1 first), strings after
// the table, a default string out of range. The disc loads banks 1-8. The screen struct's word 0 is
// its title id.
constexpr std::uint32_t kMessageBanks = 0x804069E8;
constexpr std::uint32_t kMessageBankStride = 60;
constexpr std::uint32_t kMessageBankSlots = 15;
constexpr std::uint32_t kMessageLanguage = 0x803AFBDC;
// Banks 0 and 10-12 are filled at run time, and 13 + player (13, 14) hold each player's
// fight dialogue (fn_801806CC called from 0x800A26A8; read back by fn_80180100). Bank 9 is
// the one no game code fills: ours. It holds the entry texts; while one of our pages is open
// it holds that page's bank, which repeats the entry texts first so their ids still resolve.
constexpr std::uint32_t kTextBank = 9;
constexpr std::uint32_t kEntryBank = kTextBank;
constexpr std::uint32_t kPageBank = kTextBank;
constexpr std::uint32_t kScreenRatioTitle = 0x01000049;  // "Screen Ratio"
constexpr std::uint32_t kScreenRatioRowHelp = 0x010000CC;  // the row's +0x44 as the disc ships it

// The game caches its count of a page's elements in the screen struct, the first time it
// draws the page: the count at +0x74, bit 0x4 of +0x88 set once counted; +0x04 changes with
// them. Disc values: 0, 0x02000002, 0.
constexpr std::uint32_t kScreenRatioState = kScreenRatioStruct + 0x04;
constexpr std::uint32_t kScreenRatioCount = kScreenRatioStruct + 0x74;
constexpr std::uint32_t kScreenRatioFlags = kScreenRatioStruct + 0x88;
constexpr std::uint32_t kCountedBit = 0x4;

// The screen's title is drawn from a text object (vtable kTitleTextVtable at +76, its text
// inline from +80, buffer up to +124) that the game builds from the title id just BEFORE it
// calls the screen setter, so swapping the id is too late for the title. Measured at
// 0x80741CC0 on the desktop; the page looks for it in this heap window.
constexpr std::uint32_t kTitleTextVtable = 0x802A2F14;
constexpr std::uint32_t kTitleVtableOffset = 76;
constexpr std::uint32_t kTitleTextOffset = 80;
constexpr std::uint32_t kTitleTextCapacity = 44;
constexpr std::uint32_t kTitleScanBase = 0x80700000;
constexpr std::uint32_t kTitleScanSize = 0x100000;

// The Screen Ratio page object (vtable at +76; its per-frame method is fn_80169714) draws two
// preview pictures: sprites at +116 and +120, each one's child (+92) shown while the top
// byte of its word +76 is set. The method sets both on its first frame (state word +92 goes
// 0 -> 1) and clears them when the page closes; nothing else touches them.
constexpr std::uint32_t kPreviewPageVtable = 0x802A2EFC;
constexpr std::uint32_t kPreviewPageState = 92;
constexpr std::uint32_t kPreviewSprites[2] = {116, 120};
constexpr std::uint32_t kPreviewSpriteChild = 92;
constexpr std::uint32_t kPreviewShowWord = 76;

// The fight pause runs on the same menu engine. Its page setter fn_80133D44 (r3 menu object,
// r4 new page struct) pushes the page on a stack at menu+132 (depth at menu+92). The pause
// OPTIONS pages, one per mode, are structs 0xC0 apart, element list at +0x70. A type-0x08 element opens the page struct at
// its +4 (the main pause menu's OPTIONS is one); the engine keeps the way back.
constexpr std::uint32_t kSetPagePc = 0x80133D44;
// Both hooks are --gated-pc in this gate group (bit 1 << 3), armed always on this disc: as
// --dispatch-pc they cost +18.5% cycles in gameplay (desktop, fixed work, 4 rounds).
constexpr std::uint32_t kGateGroup = 3;
constexpr std::uint32_t kMenuPageOffset = 132;
constexpr std::uint32_t kPauseOptionsFirst = 0x8027E1B0;
// 19 of them, every one opened by a type-0x08 element (k = 15 and 16 have a blank title). Their
// element lists, as the disc ships them: the originals every copy is rebuilt from (never read
// back from RAM, which a savestate can hand us already patched). The longest has 9 elements.
constexpr std::uint32_t kPauseOptionsCount = 19;
constexpr std::array<std::uint32_t, kPauseOptionsCount> kPauseOptionsLists = {
    0x8027D1F0, 0x8027D2D0, 0x8027D3B0, 0x8027D490, 0x8027D650, 0x8027D570, 0x8027D710,
    0x8027D7B0, 0x8027D850, 0x8027D970, 0x8027DAB0, 0x8027DB70, 0x8027DC30, 0x8027DD10,
    0x8027DE30, 0x8027DEF0, 0x8027DFD0, 0x8027E070, 0x8027E110};
constexpr std::uint32_t kPauseListMaxElements = 9;
constexpr std::uint32_t kPauseOptionsStride = 0xC0;
constexpr std::uint32_t kPageStructSize = 0xC0;
constexpr std::uint32_t kPageElementsOffset = 0x70;
constexpr std::uint32_t kElementLink = 0x08;
// A page's state word (+0x04): the setter sets 1, shown 2; going back pops the page without
// the setter and sets this bit (measured: 2 -> 0x400). The help line of the element that
// opens a page is the page's +0xB4.
constexpr std::uint32_t kPageStateOffset = 0x04;
constexpr std::uint32_t kPagePoppedBit = 0x400;
constexpr std::uint32_t kPageHelpOffset = 0xB4;

// The game's Sound Settings page (Options -> Sound Settings, action 0x1D): screen 0x1E, struct
// lbl_80281730 (fn_80132654's case 0x1E), laid out like Screen Ratio's: title id at +0, element
// list at +0x70. Its list as the disc ships it: Sound Output, BGM / SE / VOICE Volume, Voice
// Language (0x0C rows), a type-0x05 element, EXIT (0x09), end: 7 elements, room for one more.
// Opening a screen runs fn_80133270, which sets the first page through kSetPagePc, so an
// Options screen is a page of the same engine as the pause and a type-0x08 element on it
// pushes its page through the same setter. Notes: 2026-12-13-options-menu-us.md.
constexpr std::uint32_t kSoundScreen = 0x1E;
constexpr std::uint32_t kSoundStruct = 0x80281730;
constexpr std::uint32_t kSoundTitle = 0x0100004C;
constexpr std::uint32_t kSoundElementsPtr = kSoundStruct + kPageElementsOffset;
constexpr std::uint32_t kSoundElements = 0x80281630;
constexpr std::uint32_t kSoundListElements = 7;  // before the end element
constexpr std::uint32_t kSoundExitIndex = 6;     // EXIT: our item goes before it

// The fight pause's MAIN pages (CLOSE / COMMAND LIST / OPTIONS / EXIT, per mode): one element
// list per mode, starting with a type-0 header row (the mode title, e.g. ARCADE; measured live on
// the Deck 2026-12-17: page 0x8027FE30 -> list 0x8027EFF0), each with one type-0x08 EXIT
// element opening a YES/NO confirm page. The confirm's list:
// {0x0E header, 0x05 YES (the game's "back to the menu" action), 0x09 NO, end}. QUIT GAME is
// appended to a copy of the main list. Notes: 2026-12-13-options-menu-us.md.
constexpr std::uint32_t kPauseMainCount = 19;
constexpr std::array<std::uint32_t, kPauseMainCount> kPauseMainLists = {
    0x8027EFF0, 0x8027F0B0, 0x8027F170, 0x8027F230, 0x80299610, 0x8027F2F0, 0x8027F3F0,
    0x8027F4F0, 0x8027F6D0, 0x8027F770, 0x8027F810, 0x8027F8B0, 0x8027F950, 0x8027F9F0,
    0x8027FA90, 0x8027FB30, 0x8027FD50, 0x8027FC10, 0x8027FCB0};
constexpr std::uint32_t kPauseMainMaxElements = 8;  // 0x80299610, header row included
constexpr std::array<std::uint32_t, 2> kExitConfirmStructs = {0x8027C9F0, 0x8027CB30};
constexpr std::array<std::uint32_t, 2> kExitConfirmLists = {0x8027C970, 0x8027CAB0};
constexpr std::uint32_t kConfirmYesIndex = 1;
constexpr std::uint32_t kConfirmNoIndex = 2;
constexpr std::uint32_t kConfirmElements = 3;  // before the end element
// The confirm's question is not in its page data: the page's draw callback (struct +0x9C,
// 0x800BCE44 / 0x800BCF4C) prints fn_801800AC(2, language), message id 2 = bank 0 entry 2, an
// immediate in the code ("Return to the Title Screen?"; bank 0 is filled at run time; Deck
// 2026-12-17).
constexpr std::uint32_t kConfirmQuestionId = 2;

// MODE SELECT: another menu engine (per frame fn_80129198, set up by fn_80128D74). The top list
// holds 0x1C-byte entries {C-string label, action << 16, help message id, flags, 0x10000,
// visible callback, 0}, ending at a null label; the Arcade list follows it directly and only
// table slot 0 refers to it, so it can move to make room for a 6th entry. A confirm press (A or
// START) on an entry whose action is below 11 pushes kModeSelectTable[action] as the next level;
// 11 and up starts a mode. Levels: kModeLevels + 16 * level {min, max, cursor (halfwords), _,
// list}, the current level index at r13 + kModeLevelIndexR13. The top level's max is the
// constant 4 written at set-up. Notes: 2026-12-13-options-menu-us.md, "MODE SELECT".
constexpr std::uint32_t kModeSelectList = 0x8024F970;
constexpr std::uint32_t kModeSelectEntries = 5;
constexpr std::uint32_t kModeEntryStride = 0x1C;
constexpr std::uint32_t kModeSelectTable = 0x80290798;
constexpr std::uint32_t kModeSelectSlots = 11;
constexpr std::uint32_t kArcadeList = 0x8024FA18;
constexpr std::uint32_t kArcadeListBytes = 8 * kModeEntryStride;  // 7 entries and the end
constexpr std::uint32_t kOptionsSlot = 5;
constexpr std::uint32_t kOptionsList = 0x8024FCF0;
constexpr std::uint32_t kModeLevels = 0x803F4700;
constexpr std::uint32_t kModeLevelStride = 16;
constexpr std::int32_t kModeLevelIndexR13 = -30184;
constexpr std::uint32_t kModeButtons = 0x802B5D94;      // this frame's presses
constexpr std::uint32_t kModeConfirmButtons = 0x440;    // A (0x40) or START (0x400)
constexpr std::uint32_t kModeAlwaysVisible = 0x80128060;
// The two hooks (--gated-pc @kGateGroup): after the top level's set-up (once per MODE SELECT),
// and the input block a confirm press is read in (frames the cursor did not move).
constexpr std::uint32_t kModeSelectInitPc = 0x80128FF4;
constexpr std::uint32_t kModeSelectInputPc = 0x80129D38;

constexpr std::array<CheckedWord, 31> kCheckedWords = {{
    {kPauseOptionsFirst + kPageElementsOffset, 0x8027D1F0},
    {kScreenRatioStruct, kScreenRatioTitle},
    {kMenuListTable + 4 * kDisplayListIndex, kDisplayList},
    {kScreenRatioEntry, 0x80290B08},        // "Screen Ratio"
    {kScreenRatioEntry + 4, 0x00370000},    // its action id
    {kScreenRatioElementsPtr, kScreenRatioElements},
    {kScreenRatioElements, kElementRow},
    {kScreenRatioElements + 4, kScreenRatioRow},
    {kScreenRatioElements + kElementStride, kElementItem},
    {kScreenRatioElements + 2 * kElementStride, kElementEnd},
    {kSoundStruct, kSoundTitle},
    {kSoundElementsPtr, kSoundElements},
    {kSoundElements + kSoundExitIndex * kElementStride, kElementItem},
    {kSoundElements + kSoundExitIndex * kElementStride + 4, kExitItem},
    {kSoundElements + kSoundListElements * kElementStride, kElementEnd},
    {kExitConfirmStructs[0] + kPageElementsOffset, kExitConfirmLists[0]},
    {kExitConfirmStructs[1] + kPageElementsOffset, kExitConfirmLists[1]},
    {kExitConfirmLists[0] + kConfirmYesIndex * kElementStride, 0x05},
    {kExitConfirmLists[1] + kConfirmYesIndex * kElementStride, 0x05},
    {kExitConfirmLists[0] + kConfirmNoIndex * kElementStride, kElementItem},
    {kExitConfirmLists[1] + kConfirmNoIndex * kElementStride, kElementItem},
    {kExitConfirmLists[0] + kConfirmElements * kElementStride, kElementEnd},
    {kExitConfirmLists[1] + kConfirmElements * kElementStride, kElementEnd},
    {kPauseMainLists[0] + 4 * kElementStride, kElementLink},           // EXIT (after the header row)
    {kPauseMainLists[0] + 4 * kElementStride + 4, kExitConfirmStructs[0]},
    {kModeSelectTable, kArcadeList},
    {kModeSelectTable + 4 * kOptionsSlot, kOptionsList},
    {kModeSelectList + kModeSelectEntries * kModeEntryStride, 0},  // the top list's end
    {kModeSelectInitPc, 0xC062AA88},    // code: lfs f3,-21880(r2)
    {kModeSelectInputPc, 0x3C60802B},   // code: lis r3,0x802B
    {0x80129D40, 0x80630444},           // code: lwz r3,1092(r3), the presses
}};
}  // namespace RecompOptionsMenuUS
