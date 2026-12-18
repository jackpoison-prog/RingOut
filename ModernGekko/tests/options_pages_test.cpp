// The in-game settings page builder (RecompOptionsPages.h): guest row records, the page's
// element list and the strings they point at, laid out in big-endian guest memory.

#include "RecompOptionsMenu.h"
#include "RecompOptionsPages.h"
#include "RecompOptionsMenuUS.h"

#include <cstdint>
#include <cstdio>
#include <map>
#include <string>
#include <vector>

namespace
{
int g_failures = 0;

void Check(bool ok, const char* what)
{
  if (!ok)
  {
    std::fprintf(stderr, "FAIL: %s\n", what);
    ++g_failures;
  }
}

using namespace RecompOptionsPages;
namespace US = RecompOptionsMenuUS;

std::uint32_t Word(const GuestImage& img, std::uint32_t addr)
{
  const std::size_t o = addr - img.base;
  return (std::uint32_t{img.bytes[o]} << 24) | (std::uint32_t{img.bytes[o + 1]} << 16) |
         (std::uint32_t{img.bytes[o + 2]} << 8) | img.bytes[o + 3];
}

std::string CString(const GuestImage& img, std::uint32_t addr)
{
  std::string s;
  for (std::size_t o = addr - img.base; o < img.bytes.size() && img.bytes[o] != 0; ++o)
    s.push_back(static_cast<char>(img.bytes[o]));
  return s;
}

std::uint32_t LE(const std::vector<std::uint8_t>& b, std::size_t o)
{
  return b[o] | (std::uint32_t{b[o + 1]} << 8) | (std::uint32_t{b[o + 2]} << 16) |
         (std::uint32_t{b[o + 3]} << 24);
}

// A message id's text, read the way the game's fetch (fn_80180950) reads a bank file: count
// at +4 (little-endian), offsets from +8, strings after the table; out of range -> "".
std::string Message(const std::vector<std::uint8_t>& b, std::uint32_t b_base, std::uint32_t file,
                    std::uint32_t id)
{
  const std::size_t f = file - b_base;
  const std::uint32_t count = LE(b, f + 4), index = id & 0xFFFF;
  if (index < 1 || index > count)
    return "";
  std::string s;
  for (std::size_t o = f + 8 + 4 * count + LE(b, f + 8 + 4 * (index - 1)); b[o] != 0; ++o)
    s.push_back(static_cast<char>(b[o]));
  return s;
}

bool Inside(const GuestImage& img, std::uint32_t addr)
{
  return addr >= img.base && addr < img.base + img.bytes.size();
}

// The Screen Ratio row as the US disc ships it (22 words), the template every row copies.
RowTemplate ScreenRatioTemplate()
{
  return {{0x80290B08, 1, 0, 0, 0, 0, 0, 0x804604B0, 0x8028745C, 0x804604B8, 0x2000FFFF, 0,
           0x801693EC, 0, 0, 0, 0, 0x010000CC, 0x010000AD, 0x00020000, 0x0100004B, 0x010000D1}};
}

std::vector<RowSpec> ThreeRows()
{
  return {{"Internal Resolution", {"1x", "2x", "3x"}, "Rendering resolution.", 1},
          {"Anti-Aliasing", {"None", "2x MSAA", "4x MSAA"}, "Smooths edges.", 2},
          {"V-Sync", {"Off", "On"}, "Waits for the display.", 0}};
}

void BuildPageRecordsAreBigEndianAndStrided()
{
  const auto rows = ThreeRows();
  const GuestImage img = BuildPage(rows, US::kFreeRamBase, ScreenRatioTemplate());
  for (std::size_t i = 0; i < rows.size(); ++i)
  {
    const std::uint32_t element = img.page_addr + static_cast<std::uint32_t>(i) * US::kElementStride;
    Check(Word(img, element) == US::kElementRow, "row element type is 0x0C");
    const std::uint32_t record = Word(img, element + 4);
    Check(Inside(img, record), "record inside the image");
    Check(record == img.rows_addr + i * US::kRowStride, "records 0x58 apart");
    const std::uint32_t label = Word(img, record);
    Check(Inside(img, label) && CString(img, label) == rows[i].label, "label pointer -> label");
    Check(Word(img, record + 4) == rows[i].values.size() - 1, "word 1 is the last value index");
    Check(Word(img, record + 0x30) == 0, "no on-change callback");
    Check(Word(img, record + 0x28) == 0x2000FFFF, "flags copied from the template");
    // The game reads a row's text from message ids unless +0x50 (label) and +0x54 (values)
    // are 0; then the label is word 0 and the value names are the table at +0x1C.
    Check(Word(img, record + 0x50) == 0 && Word(img, record + 0x54) == 0, "label/value message ids cleared");
    const std::uint32_t names = Word(img, record + 0x1C);
    for (std::size_t v = 0; v < rows[i].values.size(); ++v)
      Check(CString(img, Word(img, names + 4 * static_cast<std::uint32_t>(v))) ==
                FitValue(rows[i].values[v], US::kRowValueMaxChars),
            "value name table");
  }
}

// The title and both help lines come from a private message bank the page carries: line 1
// is the row's help, line 2 (base id + value index) the value's full, unshortened name.
void BuildPageCarriesMessageBank()
{
  auto rows = ThreeRows();
  rows[0].values[2] = "3x 1920x1584 (1080p)";
  const GuestImage img = BuildPage(rows, US::kFreeRamBase, ScreenRatioTemplate(), "Video Settings");
  Check(Inside(img, img.bank_addr), "bank inside the image");
  Check(img.title_id >> 24 == US::kPageBank, "title id in the page bank");
  Check(Message(img.bytes, img.base, img.bank_addr, img.title_id) == "Video Settings", "title text");
  for (std::uint32_t i = 0; i < rows.size(); ++i)
  {
    const std::uint32_t record = img.rows_addr + i * US::kRowStride;
    const std::uint32_t help = Word(img, record + 0x44), line2 = Word(img, record + 0x48);
    Check(help >> 24 == US::kPageBank && line2 >> 24 == US::kPageBank, "help ids in the page bank");
    Check(Message(img.bytes, img.base, img.bank_addr, help) == rows[i].help, "help line 1");
    for (std::uint32_t v = 0; v < rows[i].values.size(); ++v)
      Check(Message(img.bytes, img.base, img.bank_addr, line2 + v) == rows[i].values[v],
            "help line 2 is the full value name");
  }
}

void BuildBankReadsBack()
{
  const std::vector<std::string> texts = {"one", "", "three three"};
  const auto bytes = BuildBank(texts, 0x80001000);
  for (std::uint32_t k = 0; k < texts.size(); ++k)
    Check(Message(bytes, 0x80001000, 0x80001000, k + 1) == texts[k], "bank text k");
  Check(Message(bytes, 0x80001000, 0x80001000, 4).empty(), "past the count");
}

void BuildPageStoresCurrentIndex()
{
  const auto rows = ThreeRows();
  const GuestImage img = BuildPage(rows, US::kFreeRamBase, ScreenRatioTemplate());
  Check(img.storage_addrs.size() == rows.size(), "one storage word per row");
  for (std::size_t i = 0; i < rows.size(); ++i)
  {
    Check(Word(img, img.storage_addrs[i]) == static_cast<std::uint32_t>(rows[i].current),
          "storage holds the current index");
    // The game shows and edits a row's value in the record's own word +0x08 (measured: the
    // drawer showed index 0 for every row until it was filled); that is what is read back.
    const std::uint32_t record = img.rows_addr + static_cast<std::uint32_t>(i) * US::kRowStride;
    Check(img.storage_addrs[i] == record + 0x08, "live value is the record's word +0x08");
  }
}

void BuildPageEndsWithExitThenTerminator()
{
  const auto rows = ThreeRows();
  const GuestImage img = BuildPage(rows, US::kFreeRamBase, ScreenRatioTemplate());
  const std::uint32_t exit = img.page_addr + 3 * US::kElementStride;
  Check(Word(img, exit) == US::kElementItem && Word(img, exit + 4) == US::kExitItem, "EXIT item");
  Check(Word(img, exit + US::kElementStride) == US::kElementEnd, "0x0F terminator");
}

void BuildPageFitsInFreeRam()
{
  std::vector<RowSpec> rows;
  for (int i = 0; i < 13; ++i)
    rows.push_back({"Anisotropic Filter", {"Off", "2x", "4x", "8x", "16x", "1920x1080", "2560x1440",
                                           "3840x2160"},
                    "Sharper textures at an angle. Costs a little speed.", 0});
  const GuestImage img = BuildPage(rows, US::kFreeRamBase, ScreenRatioTemplate());
  Check(img.bytes.size() <= US::kFreeRamSize, "13 rows fit in the free RAM");
  Check(img.base % 4 == 0 && img.page_addr % 4 == 0 && img.rows_addr % 4 == 0, "aligned");
}

void ValueNamesFitRowWidth()
{
  const std::string fitted = FitValue("2560x1440 (4x)", US::kRowValueMaxChars);
  Check(fitted.size() <= US::kRowValueMaxChars, "fits");
  Check(!fitted.empty() && fitted.back() != ' ', "no trailing space");
  Check(FitValue("2x MSAA", US::kRowValueMaxChars) == "2x MSAA", "short names untouched");
}

// --- RecompOptionsMenu: install, open, close, over a fake guest RAM seeded as the US disc.
struct FakeRam
{
  std::map<std::uint32_t, std::uint32_t> words;
  int writes = 0;
  RecompOptionsMenu::Memory Mem()
  {
    return {[this](std::uint32_t a) { return words.count(a) ? words[a] : 0u; },
            [this](std::uint32_t a, std::uint32_t v) {
              words[a] = v;
              ++writes;
            }};
  }
};

FakeRam UsRam()
{
  FakeRam ram;
  for (const auto& w : US::kCheckedWords)
    ram.words[w.addr] = w.value;
  const auto t = ScreenRatioTemplate();
  for (std::uint32_t k = 0; k < t.size(); ++k)
    ram.words[US::kScreenRatioRow + 4 * k] = t[k];
  // The Display list's three entries (label, action, help, 0, 0x00010000, callback, 0).
  const std::uint32_t entries[3][7] = {
      {0x80290AEE, 0x00320000, 0x010000A9, 0, 0x00010000, 0x80128060, 0},
      {0x80290AFD, 0x00330000, 0x010000AA, 0, 0x00010000, 0x80128060, 0},
      {0x80290B08, 0x00370000, 0x010000AB, 0, 0x00010000, 0x80128060, 0}};
  for (std::uint32_t e = 0; e < 3; ++e)
    for (std::uint32_t k = 0; k < 7; ++k)
      ram.words[US::kDisplayList + e * US::kListEntryStride + 4 * k] = entries[e][k];
  ram.words[US::kMessageLanguage] = 1;
  ram.words[US::kScreenRatioStruct] = US::kScreenRatioTitle;
  ram.words[US::kPauseOptionsFirst + 0x70] = 0x8027D1F0;
  ram.writes = 0;
  return ram;
}

std::vector<RowSpec> AudioRows()
{
  std::vector<std::string> volume, latency;
  for (int v = 0; v <= 100; v += 5)
    volume.push_back(std::to_string(v));
  for (int ms = 0; ms <= 200; ms += 5)
    latency.push_back(std::to_string(ms) + " ms");
  return {{"Volume", volume, "Overall volume of the game.", 20},
          {"Mute", {"OFF", "ON"}, "Silence all sound.", 0},
          {"Audio Latency", latency, "Sound buffer.", 4},
          {"Fill Audio Gaps", {"OFF", "ON"}, "Covers short gaps.", 1}};
}

struct FakeRows
{
  std::vector<int> opened, closed;  // the Video page's last apply
  int applies = 0;
  std::vector<int> audio_opened, audio_closed;
  int audio_applies = 0;
  bool blocked = false;
  std::vector<bool> ratio_closes;
  RecompOptionsMenu::Rows Rows()
  {
    return {{[] { return ThreeRows(); },
             [this](const std::vector<int>& o, const std::vector<int>& c) {
               opened = o;
               closed = c;
               ++applies;
             }},
            {[] { return AudioRows(); },
             [this](const std::vector<int>& o, const std::vector<int>& c) {
               audio_opened = o;
               audio_closed = c;
               ++audio_applies;
             }},
            [this] { return blocked; },
            [this](bool wide) { ratio_closes.push_back(wide); }};
  }
};

void NoWritesWhenDolDiffers()
{
  FakeRam ram = UsRam();
  ram.words[US::kScreenRatioElements + 4] ^= 4;
  FakeRows rows;
  RecompOptionsMenu::State st;
  Check(!st.OnSetScreen("GRSEAF", 0x05, false, ram.Mem(), rows.Rows()), "no install");
  Check(ram.writes == 0 && !st.Installed(), "zero writes on another build");
}

void NoWritesForOtherDiscs()
{
  FakeRam ram = UsRam();
  FakeRows rows;
  RecompOptionsMenu::State st;
  st.OnSetScreen("GRSJAF", 0x05, false, ram.Mem(), rows.Rows());
  Check(ram.writes == 0, "zero writes on JP");
}

void EntryAbsentUnderNetplayAndReplay()
{
  FakeRam ram = UsRam();
  FakeRows rows;
  RecompOptionsMenu::State st;
  st.OnSetScreen("GRSEAF", 0x05, /*locked=*/true, ram.Mem(), rows.Rows());
  Check(ram.writes == 0, "nothing written while locked");
}

void InstallAddsFourthDisplayEntry()
{
  FakeRam ram = UsRam();
  FakeRows rows;
  RecompOptionsMenu::State st;
  st.OnSetScreen("GRSEAF", 0x05, false, ram.Mem(), rows.Rows());
  const std::uint32_t list = ram.words[US::kMenuListTable + 4 * US::kDisplayListIndex];
  Check(list == RecompOptionsMenu::kListAddr, "Display list repointed");
  Check(ram.words[list] == 0x80290AEE, "game entries copied");
  const std::uint32_t ours = list + 3 * US::kListEntryStride;
  Check(ram.words[ours + 4] == 0x00370000, "our entry carries Screen Ratio's action");
  Check(ram.words[ours + US::kListEntryStride] == 0, "terminator after it");
  std::string label;
  for (std::uint32_t a = ram.words[ours];; ++a)
  {
    const char c = static_cast<char>(ram.words[a & ~3u] >> (24 - 8 * (a & 3)));
    if (c == 0)
      break;
    label.push_back(c);
  }
  Check(label == "Video Settings", "entry label");

  // Its help line comes from the entry bank, installed in the current language's slot.
  const std::uint32_t slot = US::kMessageBanks + US::kMessageBankStride * 1 + 4 * US::kEntryBank;
  const std::uint32_t help = ram.words[ours + 8];
  Check(help >> 24 == US::kEntryBank, "entry help id in the entry bank");
  Check(ram.words[slot] > ours && ram.words[slot] < RecompOptionsMenu::kPageBase, "entry bank before the page");
  std::vector<std::uint8_t> bytes;
  for (std::uint32_t a = US::kFreeRamBase; a < RecompOptionsMenu::kPageBase; a += 4)
    for (int b = 0; b < 4; ++b)
      bytes.push_back(static_cast<std::uint8_t>(ram.words[a] >> (24 - 8 * b)));
  Check(Message(bytes, US::kFreeRamBase, ram.words[slot], help) == RecompOptionsMenu::kEntryHelp,
        "entry help text");
  Check(RecompOptionsMenu::kEntryBankAddr +
                BuildBank({RecompOptionsMenu::kEntryHelp}, RecompOptionsMenu::kEntryBankAddr).size() <=
            RecompOptionsMenu::kPageBase,
        "entry bank ends before the page");
}

void OpenSwapsOnlyForOurItem()
{
  FakeRam ram = UsRam();
  FakeRows rows;
  RecompOptionsMenu::State st;
  st.OnSetScreen("GRSEAF", 0x05, false, ram.Mem(), rows.Rows());
  ram.words[US::kLevel2List] = RecompOptionsMenu::kListAddr;
  ram.words[US::kLevel2Cursor] = 2u << 16;  // Screen Ratio itself
  st.OnSetScreen("GRSEAF", US::kScreenRatioScreen, false, ram.Mem(), rows.Rows());
  Check(ram.words[US::kScreenRatioElementsPtr] == US::kScreenRatioElements, "Screen Ratio untouched");
  Check(!st.Open(), "not ours");
  ram.words[US::kLevel2Cursor] = 3u << 16;  // Video Settings
  st.OnSetScreen("GRSEAF", US::kScreenRatioScreen, false, ram.Mem(), rows.Rows());
  Check(st.Open(), "ours");
  Check(ram.words[US::kScreenRatioElementsPtr] == RecompOptionsMenu::kPageBase, "elements -> our page");
  const auto img = BuildPage(ThreeRows(), RecompOptionsMenu::kPageBase, ScreenRatioTemplate(),
                             RecompOptionsMenu::kPageTitle, RecompOptionsMenu::EntryTexts());
  const std::uint32_t slot = US::kMessageBanks + US::kMessageBankStride * 1 + 4 * US::kPageBank;
  Check(ram.words[slot] == img.bank_addr, "page bank installed for the current language");
  Check(ram.words[US::kScreenRatioStruct] == img.title_id, "title -> Video Settings");
}

// The game caches its count of the page's elements in the shared struct (+0x74, with bit
// 0x4 of +0x88 marking it counted; +0x04 changes with it). Measured: after our 14-element
// page, the game's own Screen Ratio page drew 14 elements, 12 of them past its end. Opening
// must make the game recount ours; closing must give the game back exactly its own state.
void CachedCountResetBothWays()
{
  FakeRam ram = UsRam();
  FakeRows rows;
  RecompOptionsMenu::State st;
  st.OnSetScreen("GRSEAF", 0x05, false, ram.Mem(), rows.Rows());
  // The game's own page was visited before: counted, 2 elements.
  ram.words[US::kScreenRatioStruct + 0x04] = 0;
  ram.words[US::kScreenRatioCount] = 2;
  ram.words[US::kScreenRatioFlags] = 0x02000006;
  ram.words[US::kLevel2List] = RecompOptionsMenu::kListAddr;
  ram.words[US::kLevel2Cursor] = 3u << 16;
  st.OnSetScreen("GRSEAF", US::kScreenRatioScreen, false, ram.Mem(), rows.Rows());
  Check(ram.words[US::kScreenRatioCount] == 0, "open: count cleared");
  Check(ram.words[US::kScreenRatioFlags] == 0x02000002, "open: counted bit cleared");
  // The game counts ours.
  ram.words[US::kScreenRatioStruct + 0x04] = 2;
  ram.words[US::kScreenRatioCount] = 4;
  ram.words[US::kScreenRatioFlags] = 0x02000006;
  ram.words[US::kScreenWord] = US::kScreenRatioScreen;
  st.OnSetScreen("GRSEAF", 0, false, ram.Mem(), rows.Rows());
  Check(ram.words[US::kScreenRatioCount] == 2 && ram.words[US::kScreenRatioFlags] == 0x02000006 &&
            ram.words[US::kScreenRatioStruct + 0x04] == 0,
        "close: the game's own cached state back");
}

// The game's own Screen Ratio page: leaving it hands the player's choice to RingOut's
// widescreen setting; our page never does.
void GameScreenRatioCloseReportsChoice()
{
  FakeRam ram = UsRam();
  FakeRows rows;
  RecompOptionsMenu::State st;
  st.OnSetScreen("GRSEAF", 0x05, false, ram.Mem(), rows.Rows());
  ram.words[US::kLevel2List] = RecompOptionsMenu::kListAddr;
  ram.words[US::kLevel2Cursor] = 2u << 16;  // the game's Screen Ratio
  st.OnSetScreen("GRSEAF", US::kScreenRatioScreen, false, ram.Mem(), rows.Rows());
  ram.words[US::kScreenWord] = US::kScreenRatioScreen;
  ram.words[US::kScreenRatioRow + 8] = 1;  // the player picked WIDE
  st.OnSetScreen("GRSEAF", 0, false, ram.Mem(), rows.Rows());
  Check(rows.ratio_closes == std::vector<bool>({true}), "game page close reports WIDE");

  ram.words[US::kScreenWord] = 0;
  ram.words[US::kLevel2Cursor] = 3u << 16;  // ours
  st.OnSetScreen("GRSEAF", US::kScreenRatioScreen, false, ram.Mem(), rows.Rows());
  ram.words[US::kScreenWord] = US::kScreenRatioScreen;
  st.OnSetScreen("GRSEAF", 0, false, ram.Mem(), rows.Rows());
  Check(rows.ratio_closes.size() == 1, "our page close does not report");
}

// While 4:3 blocks widescreen, the game's Screen Ratio row says why (help line 1), and gets
// its own help back on close.
void GameScreenRatioLockedHelp()
{
  FakeRam ram = UsRam();
  FakeRows rows;
  rows.blocked = true;
  RecompOptionsMenu::State st;
  st.OnSetScreen("GRSEAF", 0x05, false, ram.Mem(), rows.Rows());
  const std::uint32_t help = US::kScreenRatioRow + 0x44;
  ram.words[US::kLevel2List] = RecompOptionsMenu::kListAddr;
  ram.words[US::kLevel2Cursor] = 2u << 16;
  st.OnSetScreen("GRSEAF", US::kScreenRatioScreen, false, ram.Mem(), rows.Rows());
  Check(ram.words[help] == RecompOptionsPages::MessageId(US::kEntryBank, 2), "locked help id");
  std::vector<std::uint8_t> bytes;
  for (std::uint32_t a = US::kFreeRamBase; a < RecompOptionsMenu::kPageBase; a += 4)
    for (int b = 0; b < 4; ++b)
      bytes.push_back(static_cast<std::uint8_t>(ram.words[a] >> (24 - 8 * b)));
  const std::uint32_t slot = US::kMessageBanks + US::kMessageBankStride * 1 + 4 * US::kEntryBank;
  Check(Message(bytes, US::kFreeRamBase, ram.words[slot], ram.words[help]) ==
            RecompOptionsMenu::kLockedHelp,
        "locked help text");
  ram.words[US::kScreenWord] = US::kScreenRatioScreen;
  st.OnSetScreen("GRSEAF", 0, false, ram.Mem(), rows.Rows());
  Check(ram.words[help] == 0x010000CC, "game help restored");
}

// --- The fight pause: OPTIONS pages (one per mode) get a VIDEO SETTINGS element (type 0x08,
// "open page struct") naming our page struct; pushing ours builds the rows.
void SeedPause(FakeRam& ram)
{
  const std::uint32_t a = US::kPauseOptionsFirst, b = a + US::kPauseOptionsStride;
  ram.words[a + 0x70] = 0x8027D1F0;
  ram.words[b + 0x70] = 0x8027D2D0;
  ram.words[a] = 0x01000002;
  ram.words[b] = 0x01000003;
  const std::uint32_t la[4][4] = {{9, 0x8027C7CC, 0x02000045, 1}, {0xC, 0x802877E0, 0, 1},
                                  {7, 0x8027C7E4, 0x01000045, 1}, {0xF, 0, 0, 0}};
  const std::uint32_t lb[3][4] = {{9, 0x8027C7CC, 0x02000045, 1}, {0xC, 0x80287B50, 0, 1}, {0xF, 0, 0, 0}};
  for (std::uint32_t e = 0; e < 4; ++e)
    for (std::uint32_t k = 0; k < 4; ++k)
      ram.words[0x8027D1F0 + e * 0x20 + 4 * k] = la[e][k];
  for (std::uint32_t e = 0; e < 3; ++e)
    for (std::uint32_t k = 0; k < 4; ++k)
      ram.words[0x8027D2D0 + e * 0x20 + 4 * k] = lb[e][k];
  ram.writes = 0;
}

std::vector<std::uint32_t> Types(FakeRam& ram, std::uint32_t list)
{
  std::vector<std::uint32_t> t;
  for (std::uint32_t a = list; t.size() < 20; a += 0x20)
  {
    t.push_back(ram.words[a]);
    if (ram.words[a] == US::kElementEnd)
      break;
  }
  return t;
}

constexpr std::uint32_t kMenu = 0x8073B460;

#include "pause_main_disc.inc"
#include "mode_select_disc.inc"

void SeedPauseMain(FakeRam& ram)
{
  for (const auto& [addr, value] : kPauseMainDisc)
    ram.words[addr] = value;
  ram.writes = 0;
}

// The pause main lists and the EXIT confirm as the disc ships them.
void PauseMainFactsMatchDisc()
{
  FakeRam ram;
  SeedPauseMain(ram);
  for (const std::uint32_t list : US::kPauseMainLists)
  {
    std::uint32_t n = 0, confirms = 0;
    for (; ram.words[list + n * US::kElementStride] != US::kElementEnd && n < 20; ++n)
    {
      const std::uint32_t e = list + n * US::kElementStride;
      if (ram.words[e] == 8 && (ram.words[e + 4] == US::kExitConfirmStructs[0] ||
                                ram.words[e + 4] == US::kExitConfirmStructs[1]))
        ++confirms;
    }
    Check(n <= US::kPauseMainMaxElements, "pause main list within the max");
    // The page points at the header row (type 0, the mode title), not at CLOSE: the first
    // build had the CLOSE row's address and never matched the live page.
    Check(ram.words[list] == 0 && ram.words[list + 4] == 0, "list starts at its header row");
    Check(ram.words[list + US::kElementStride] == 9, "then CLOSE");
    Check(confirms == 1, "one EXIT link to a confirm page");
  }
  for (const std::uint32_t s : US::kExitConfirmStructs)
  {
    const std::uint32_t l = ram.words[s + US::kPageElementsOffset];
    Check(ram.words[l] == 0xE, "confirm header");
    Check(ram.words[l + US::kConfirmYesIndex * US::kElementStride] == 5, "confirm YES is type 5");
    Check(ram.words[l + US::kConfirmNoIndex * US::kElementStride] == US::kElementItem, "confirm NO is type 9");
    Check(ram.words[l + 3 * US::kElementStride] == US::kElementEnd, "confirm end");
    bool checked = false;
    for (const auto& w : US::kCheckedWords)
      checked |= w.addr == s + US::kPageElementsOffset && w.value == l;
    Check(checked, "confirm list pointer is a checked word");
  }
}

void PausePushAddsVideoItem()
{
  FakeRam ram = UsRam();
  SeedPause(ram);
  FakeRows rows;
  RecompOptionsMenu::State st;
  st.OnSetPage("GRSEAF", kMenu, US::kPauseOptionsFirst, false, ram.Mem(), rows.Rows());
  const std::uint32_t list = ram.words[US::kPauseOptionsFirst + 0x70];
  Check(list == RecompOptionsMenu::kPauseListAddr, "pause list repointed to the copy");
  Check(Types(ram, list) ==
            std::vector<std::uint32_t>({9, 0xC, 7, US::kElementLink, US::kElementLink, 0xF}),
        "video and audio items after the game's elements");
  Check(ram.words[list + 3 * 0x20 + 4] == RecompOptionsMenu::kPauseStructAddr, "item opens our page");
  Check(ram.words[list + 3 * 0x20 + 8] == RecompOptionsPages::MessageId(US::kEntryBank, 3),
        "item label from the entry bank");
}

void PausePushRebuildsFromOriginal()
{
  FakeRam ram = UsRam();
  SeedPause(ram);
  FakeRows rows;
  RecompOptionsMenu::State st;
  const std::uint32_t b = US::kPauseOptionsFirst + US::kPauseOptionsStride;
  st.OnSetPage("GRSEAF", kMenu, US::kPauseOptionsFirst, false, ram.Mem(), rows.Rows());
  st.OnSetPage("GRSEAF", kMenu, b, false, ram.Mem(), rows.Rows());
  Check(ram.words[b + 0x70] == RecompOptionsMenu::kPauseListAddr, "mode B repointed");
  Check(Types(ram, RecompOptionsMenu::kPauseListAddr) ==
            std::vector<std::uint32_t>({9, 0xC, US::kElementLink, US::kElementLink, 0xF}),
        "mode B shows its own elements and our two items");
  Check(ram.words[RecompOptionsMenu::kPauseListAddr + 0x20 + 4] == 0x80287B50, "mode B's row");
  // Back to mode A: rebuilt from A's original list, not from the copy.
  st.OnSetPage("GRSEAF", kMenu, US::kPauseOptionsFirst, false, ram.Mem(), rows.Rows());
  Check(Types(ram, RecompOptionsMenu::kPauseListAddr) ==
            std::vector<std::uint32_t>({9, 0xC, 7, US::kElementLink, US::kElementLink, 0xF}),
        "mode A rebuilt from its original");
}

void PauseOurPageBuiltOnPush()
{
  FakeRam ram = UsRam();
  SeedPause(ram);
  FakeRows rows;
  RecompOptionsMenu::State st;
  st.OnSetPage("GRSEAF", kMenu, US::kPauseOptionsFirst, false, ram.Mem(), rows.Rows());
  ram.words[kMenu + US::kMenuPageOffset] = US::kPauseOptionsFirst;
  st.OnSetPage("GRSEAF", kMenu, RecompOptionsMenu::kPauseStructAddr, false, ram.Mem(), rows.Rows());
  const std::uint32_t ours = RecompOptionsMenu::kPauseStructAddr;
  Check(ram.words[ours + 0x70] == RecompOptionsMenu::kPageBase, "our struct -> our rows");
  Check(ram.words[ours + 0x74] == 0, "uncounted");
  const auto img = BuildPage(ThreeRows(), RecompOptionsMenu::kPageBase, ScreenRatioTemplate(),
                             RecompOptionsMenu::kPageTitle, RecompOptionsMenu::EntryTexts());
  Check(ram.words[img.storage_addrs[1]] == 2, "rows hold the current values");
  const std::uint32_t slot = US::kMessageBanks + US::kMessageBankStride * 1 + 4 * US::kPageBank;
  Check(ram.words[slot] == img.bank_addr, "page bank installed");
}

void PauseLeaveApplies()
{
  FakeRam ram = UsRam();
  SeedPause(ram);
  FakeRows rows;
  RecompOptionsMenu::State st;
  st.OnSetPage("GRSEAF", kMenu, US::kPauseOptionsFirst, false, ram.Mem(), rows.Rows());
  ram.words[kMenu + US::kMenuPageOffset] = US::kPauseOptionsFirst;
  st.OnSetPage("GRSEAF", kMenu, RecompOptionsMenu::kPauseStructAddr, false, ram.Mem(), rows.Rows());
  ram.words[kMenu + US::kMenuPageOffset] = RecompOptionsMenu::kPauseStructAddr;
  const auto img = BuildPage(ThreeRows(), RecompOptionsMenu::kPageBase, ScreenRatioTemplate(),
                             RecompOptionsMenu::kPageTitle, RecompOptionsMenu::EntryTexts());
  ram.words[img.storage_addrs[0]] = 2;
  st.OnSetPage("GRSEAF", kMenu, US::kPauseOptionsFirst, false, ram.Mem(), rows.Rows());
  Check(rows.applies == 1 && rows.closed == std::vector<int>({2, 2, 0}), "back applies");
  const std::uint32_t slot = US::kMessageBanks + US::kMessageBankStride * 1 + 4 * US::kPageBank;
  Check(ram.words[slot] == RecompOptionsMenu::kEntryBankAddr, "page bank swapped back");
  // Leaving the pause altogether from our page also applies, at the next page change anywhere.
  ram.words[kMenu + US::kMenuPageOffset] = US::kPauseOptionsFirst;
  st.OnSetPage("GRSEAF", kMenu, RecompOptionsMenu::kPauseStructAddr, false, ram.Mem(), rows.Rows());
  st.OnSetScreen("GRSEAF", 0x05, false, ram.Mem(), rows.Rows());
  Check(rows.applies == 2, "closed pause applies at the next screen change");
}

// Going back pops the page without the setter; the page's state word gets kPagePoppedBit.
void PauseBackDetectedByFrame()
{
  FakeRam ram = UsRam();
  SeedPause(ram);
  FakeRows rows;
  RecompOptionsMenu::State st;
  st.OnSetPage("GRSEAF", kMenu, US::kPauseOptionsFirst, false, ram.Mem(), rows.Rows());
  st.OnSetPage("GRSEAF", kMenu, RecompOptionsMenu::kPauseStructAddr, false, ram.Mem(), rows.Rows());
  ram.words[RecompOptionsMenu::kPauseStructAddr + 4] = 2;  // shown
  st.OnFrame("GRSEAF", false, ram.Mem(), rows.Rows());
  Check(rows.applies == 0 && st.PauseOpen(), "still open while shown");
  ram.words[RecompOptionsMenu::kPauseStructAddr + 4] = US::kPagePoppedBit;
  st.OnFrame("GRSEAF", false, ram.Mem(), rows.Rows());
  Check(rows.applies == 1 && !st.PauseOpen(), "popped: applied");
}

// Our item's help line (from the page struct it opens) is ours, not "Open the Options Menu."
void PauseItemHelpIsOurs()
{
  FakeRam ram = UsRam();
  SeedPause(ram);
  ram.words[US::kPauseOptionsFirst + US::kPageHelpOffset] = 0x0200007D;
  FakeRows rows;
  RecompOptionsMenu::State st;
  st.OnSetPage("GRSEAF", kMenu, US::kPauseOptionsFirst, false, ram.Mem(), rows.Rows());
  Check(ram.words[RecompOptionsMenu::kPauseStructAddr + US::kPageHelpOffset] ==
            RecompOptionsPages::MessageId(US::kEntryBank, 1),
        "our struct's help = the entry help");
  Check(ram.words[US::kPauseOptionsFirst + US::kPageHelpOffset] == 0x0200007D, "game page help kept");
}

// The game loads each player's fight dialogue into banks 13 and 14 (13 + player, 0x800A26A8):
// ours must never touch them, in any flow, and ours is the bank no game code fills (9).
void GameDialogueBanksUntouched()
{
  FakeRam ram = UsRam();
  SeedPause(ram);
  const std::uint32_t row = US::kMessageBanks + US::kMessageBankStride * 1;
  ram.words[row + 4 * 13] = 0x80AAAA00;
  ram.words[row + 4 * 14] = 0x80BBBB00;
  FakeRows rows;
  RecompOptionsMenu::State st;
  // Options screen: Display list, our page, back.
  st.OnSetScreen("GRSEAF", 0x05, false, ram.Mem(), rows.Rows());
  ram.words[US::kLevel2List] = RecompOptionsMenu::kListAddr;
  ram.words[US::kLevel2Cursor] = 3u << 16;
  st.OnSetScreen("GRSEAF", US::kScreenRatioScreen, false, ram.Mem(), rows.Rows());
  Check(st.Open(), "options page opened");
  ram.words[US::kScreenWord] = US::kScreenRatioScreen;
  st.OnSetScreen("GRSEAF", 0x05, false, ram.Mem(), rows.Rows());
  ram.words[US::kScreenWord] = 0x05;
  // Fight pause: OPTIONS, our page, back.
  st.OnSetPage("GRSEAF", kMenu, US::kPauseOptionsFirst, false, ram.Mem(), rows.Rows());
  st.OnSetPage("GRSEAF", kMenu, RecompOptionsMenu::kPauseStructAddr, false, ram.Mem(), rows.Rows());
  ram.words[RecompOptionsMenu::kPauseStructAddr + 4] = US::kPagePoppedBit;
  st.OnFrame("GRSEAF", false, ram.Mem(), rows.Rows());
  Check(ram.words[row + 4 * 13] == 0x80AAAA00 && ram.words[row + 4 * 14] == 0x80BBBB00,
        "dialogue banks 13 and 14 untouched");
  Check(US::kEntryBank == 9 && US::kPageBank == 9, "our texts live in bank 9");
  Check(ram.words[row + 4 * 9] == RecompOptionsMenu::kEntryBankAddr, "bank 9 back to the entry texts");
}

// One slot serves both: the page bank repeats the entry texts first, so their ids hold while
// the page is open; the title follows them.
void PageBankKeepsEntryTexts()
{
  const auto img = BuildPage(ThreeRows(), RecompOptionsMenu::kPageBase, ScreenRatioTemplate(),
                             RecompOptionsMenu::kPageTitle, RecompOptionsMenu::EntryTexts());
  Check(img.title_id == RecompOptionsPages::MessageId(US::kPageBank, 9), "title after the 8 entry texts");
}

// --- Final review fixes ---

// A savestate (or Auto-Resume) made after Install holds our patches. A fresh State on that
// RAM must install (not refuse), and must not add the entry twice.
void InstallOnPatchedRam()
{
  FakeRam ram = UsRam();
  SeedPause(ram);
  FakeRows rows;
  {
    RecompOptionsMenu::State first;
    first.OnSetScreen("GRSEAF", 0x05, false, ram.Mem(), rows.Rows());
    first.OnSetPage("GRSEAF", kMenu, US::kPauseOptionsFirst, false, ram.Mem(), rows.Rows());
    ram.words[US::kLevel2List] = RecompOptionsMenu::kListAddr;
    ram.words[US::kLevel2Cursor] = 3u << 16;
    first.OnSetScreen("GRSEAF", US::kScreenRatioScreen, false, ram.Mem(), rows.Rows());
    Check(first.Open(), "page open when the state is saved");
  }
  RecompOptionsMenu::State fresh;  // a relaunch, Auto-Resume loading that RAM
  ram.words[US::kScreenWord] = US::kScreenRatioScreen;
  fresh.OnSetScreen("GRSEAF", 0x05, false, ram.Mem(), rows.Rows());
  Check(fresh.Installed(), "installs over its own patches");
  const std::uint32_t end = RecompOptionsMenu::kListAddr + 4 * US::kListEntryStride;
  Check(ram.words[end] == 0 && ram.words[end - US::kListEntryStride] == RecompOptionsMenu::kLabelAddr,
        "one entry, not two");
  Check(ram.words[US::kScreenRatioElementsPtr] == US::kScreenRatioElements,
        "stale page from the state put back");
  Check(ram.words[US::kScreenRatioStruct] == US::kScreenRatioTitle, "stale title put back");
}

// After a state load our bookkeeping follows the loaded RAM, and the load writes nothing.
void StateLoadFollowsRam()
{
  FakeRam ram = UsRam();
  SeedPause(ram);
  FakeRows rows;
  RecompOptionsMenu::State st;
  st.OnSetScreen("GRSEAF", 0x05, false, ram.Mem(), rows.Rows());
  ram.words[US::kLevel2List] = RecompOptionsMenu::kListAddr;
  ram.words[US::kLevel2Cursor] = 3u << 16;
  st.OnSetScreen("GRSEAF", US::kScreenRatioScreen, false, ram.Mem(), rows.Rows());
  ram.words[US::kScreenWord] = US::kScreenRatioScreen;
  const FakeRam open_ram = ram;  // a state saved with our page up

  // Close it, then load the state: the page is up again, and closing applies only what
  // changed after the load.
  st.OnSetScreen("GRSEAF", 0x05, false, ram.Mem(), rows.Rows());
  ram.words[US::kScreenWord] = 0x05;
  Check(rows.applies == 1 && !st.Open(), "closed once");
  ram = open_ram;
  ram.writes = 0;
  st.OnStateLoaded(ram.Mem(), rows.Rows());
  Check(ram.writes == 0, "a load writes nothing");
  Check(st.Open(), "page open again from the loaded RAM");
  const auto img = BuildPage(ThreeRows(), RecompOptionsMenu::kPageBase, ScreenRatioTemplate(),
                             RecompOptionsMenu::kPageTitle, RecompOptionsMenu::EntryTexts());
  ram.words[img.storage_addrs[2]] = 1;
  st.OnSetScreen("GRSEAF", 0x05, false, ram.Mem(), rows.Rows());
  Check(rows.applies == 2 && rows.opened == std::vector<int>({1, 2, 0}) &&
            rows.closed == std::vector<int>({1, 2, 1}),
        "close after load applies the loaded page");
  Check(ram.words[US::kScreenRatioElementsPtr] == US::kScreenRatioElements, "game page restored");

  // Load a state with no page up while ours is open: closed, nothing applied.
  FakeRam plain = UsRam();
  SeedPause(plain);
  st.OnSetScreen("GRSEAF", 0x05, false, ram.Mem(), rows.Rows());
  ram.words[US::kLevel2List] = RecompOptionsMenu::kListAddr;
  ram.words[US::kLevel2Cursor] = 3u << 16;
  ram.words[US::kScreenWord] = 0x05;
  st.OnSetScreen("GRSEAF", US::kScreenRatioScreen, false, ram.Mem(), rows.Rows());
  Check(st.Open(), "open before the load");
  st.OnStateLoaded(plain.Mem(), rows.Rows());
  Check(!st.Open() && !st.PauseOpen() && rows.applies == 2, "load closes without applying");
  Check(!st.Installed(), "unpatched RAM: install again at the next hook");
  st.OnSetScreen("GRSEAF", 0x05, false, plain.Mem(), rows.Rows());
  Check(st.Installed() && plain.words[US::kMenuListTable + 4 * US::kDisplayListIndex] ==
                              RecompOptionsMenu::kListAddr,
        "reinstalled");

  // A state saved on our pause page.
  FakeRam p = UsRam();
  SeedPause(p);
  RecompOptionsMenu::State a;
  a.OnSetPage("GRSEAF", kMenu, US::kPauseOptionsFirst, false, p.Mem(), rows.Rows());
  a.OnSetPage("GRSEAF", kMenu, RecompOptionsMenu::kPauseStructAddr, false, p.Mem(), rows.Rows());
  p.words[RecompOptionsMenu::kPauseStructAddr + 4] = 2;
  RecompOptionsMenu::State b;
  b.OnStateLoaded(p.Mem(), rows.Rows());
  Check(b.PauseOpen() && !b.Open(), "pause page adopted");
  p.words[RecompOptionsMenu::kPauseStructAddr + 4] = US::kPagePoppedBit;
  b.OnFrame("GRSEAF", false, p.Mem(), rows.Rows());
  Check(!b.PauseOpen() && rows.applies == 3, "and closes on back");
}

// Every pause OPTIONS list on the disc fits; the longest has 9 elements (k=9).
void PauseLongestListFits()
{
  FakeRam ram = UsRam();
  SeedPause(ram);
  const std::uint32_t k = 9, list = US::kPauseOptionsLists[k];
  const std::uint32_t page = US::kPauseOptionsFirst + k * US::kPauseOptionsStride;
  const std::uint32_t kinds[10] = {9, 0xC, 0xC, 0xC, 0xC, 0xC, 0xC, 0xC, 7, 0xF};
  for (std::uint32_t e = 0; e < 10; ++e)
    ram.words[list + e * 0x20] = kinds[e];
  ram.words[page + 0x70] = list;
  ram.words[RecompOptionsMenu::kPauseStructAddr] = 0xDEADBEEF;
  FakeRows rows;
  RecompOptionsMenu::State st;
  st.OnSetPage("GRSEAF", kMenu, page, false, ram.Mem(), rows.Rows());
  Check(ram.words[page + 0x70] == RecompOptionsMenu::kPauseListAddr, "9-element list gets the item");
  const std::vector<std::uint32_t> want = {9,   0xC, 0xC, 0xC, 0xC, 0xC, 0xC, 0xC, 7,
                                           US::kElementLink, US::kElementLink, 0xF};
  Check(Types(ram, RecompOptionsMenu::kPauseListAddr) == want, "all 9 + ours + end");
  Check(RecompOptionsMenu::kPauseListAddr + 12 * 0x20 <= RecompOptionsMenu::kPauseStructAddr,
        "list buffer ends before our struct");
  Check(US::kPauseOptionsCount == 19, "19 pause OPTIONS pages");

  // One element more than the buffer holds: refused, nothing written past it.
  ram.words[list + 9 * 0x20] = 0xC;
  ram.words[list + 10 * 0x20] = 0xF;
  ram.words[page + 0x70] = list;
  ram.words[RecompOptionsMenu::kPauseStructAddr] = 0xDEADBEEF;
  RecompOptionsMenu::State st2;
  st2.OnSetPage("GRSEAF", kMenu, page, false, ram.Mem(), rows.Rows());
  Check(ram.words[page + 0x70] == list, "too long: left alone");
  Check(ram.words[RecompOptionsMenu::kPauseStructAddr] == 0xDEADBEEF, "no write past the buffer");
}

// Under a lock, a page we patched earlier shows its own list again (the shared buffer may
// hold another mode's).
void PauseLockedRestoresPatchedList()
{
  FakeRam ram = UsRam();
  SeedPause(ram);
  FakeRows rows;
  RecompOptionsMenu::State st;
  const std::uint32_t b = US::kPauseOptionsFirst + US::kPauseOptionsStride;
  st.OnSetPage("GRSEAF", kMenu, US::kPauseOptionsFirst, false, ram.Mem(), rows.Rows());
  st.OnSetPage("GRSEAF", kMenu, b, false, ram.Mem(), rows.Rows());
  st.OnSetPage("GRSEAF", kMenu, US::kPauseOptionsFirst, /*locked=*/true, ram.Mem(), rows.Rows());
  Check(ram.words[US::kPauseOptionsFirst + 0x70] == 0x8027D1F0, "locked: own list back");
  Check(ram.words[US::kPauseOptionsFirst + 0x74] == 0, "and recounted");
}

// The game's own Screen Ratio page reports a choice only if the player changed it there: a
// change made in the Escape overlay while it was up must not be undone on B.
void GameRatioReportsOnlyAChange()
{
  FakeRam ram = UsRam();
  FakeRows rows;
  RecompOptionsMenu::State st;
  st.OnSetScreen("GRSEAF", 0x05, false, ram.Mem(), rows.Rows());
  ram.words[US::kLevel2List] = RecompOptionsMenu::kListAddr;
  ram.words[US::kLevel2Cursor] = 2u << 16;
  st.OnSetScreen("GRSEAF", US::kScreenRatioScreen, false, ram.Mem(), rows.Rows());
  ram.words[US::kScreenWord] = US::kScreenRatioScreen;
  st.OnSetScreen("GRSEAF", 0, false, ram.Mem(), rows.Rows());  // B, nothing changed
  Check(rows.ratio_closes.empty(), "no change: nothing reported");
}

// No guest write from the per-frame check while locked (a recording started under the page).
void PauseFrameLockedWritesNothing()
{
  FakeRam ram = UsRam();
  SeedPause(ram);
  FakeRows rows;
  RecompOptionsMenu::State st;
  st.OnSetPage("GRSEAF", kMenu, US::kPauseOptionsFirst, false, ram.Mem(), rows.Rows());
  st.OnSetPage("GRSEAF", kMenu, RecompOptionsMenu::kPauseStructAddr, false, ram.Mem(), rows.Rows());
  ram.words[RecompOptionsMenu::kPauseStructAddr + 4] = US::kPagePoppedBit;
  ram.writes = 0;
  st.OnFrame("GRSEAF", /*locked=*/true, ram.Mem(), rows.Rows());
  Check(ram.writes == 0, "locked: no write");
}

void PauseNothingWhenLockedOrForeign()
{
  FakeRam ram = UsRam();
  SeedPause(ram);
  FakeRows rows;
  RecompOptionsMenu::State st;
  st.OnSetPage("GRSEAF", kMenu, US::kPauseOptionsFirst, /*locked=*/true, ram.Mem(), rows.Rows());
  Check(ram.writes == 0, "locked: nothing");
  st.OnSetPage("GRSJAF", kMenu, US::kPauseOptionsFirst, false, ram.Mem(), rows.Rows());
  Check(ram.writes == 0, "other disc: nothing");
  ram.words[US::kPauseOptionsFirst + 0x70] ^= 0x20;
  st.OnSetPage("GRSEAF", kMenu, US::kPauseOptionsFirst, false, ram.Mem(), rows.Rows());
  Check(ram.writes == 0, "other build: nothing");
}

// The title is a text object the game builds just before the screen setter runs, so the page
// rewrites its inline text: only an exact "Screen Ratio" object, and only when it is unique.
void TitleObjectRewritten()
{
  for (int copies = 1; copies <= 2; ++copies)
  {
    FakeRam ram = UsRam();
    FakeRows rows;
    RecompOptionsMenu::State st;
    st.OnSetScreen("GRSEAF", 0x05, false, ram.Mem(), rows.Rows());
    const std::uint32_t objs[2] = {US::kTitleScanBase + 0x41CC0, US::kTitleScanBase + 0x50000};
    for (int c = 0; c < copies; ++c)
    {
      ram.words[objs[c] + 76] = US::kTitleTextVtable;
      ram.words[objs[c] + 80] = 0x53637265;  // "Scre"
      ram.words[objs[c] + 84] = 0x656E2052;  // "en R"
      ram.words[objs[c] + 88] = 0x6174696F;  // "atio"
      ram.words[objs[c] + 92] = 0;
    }
    ram.words[US::kLevel2List] = RecompOptionsMenu::kListAddr;
    ram.words[US::kLevel2Cursor] = 3u << 16;
    st.OnSetScreen("GRSEAF", US::kScreenRatioScreen, false, ram.Mem(), rows.Rows());
    const bool rewritten = ram.words[objs[0] + 80] == 0x56696465;  // "Vide"
    if (copies == 1)
      Check(rewritten && ram.words[objs[0] + 92] == 0x67730000, "unique title -> \"Video Settings\"");
    else
      Check(!rewritten, "two candidates: leave both alone");
  }
}

// The Screen Ratio page object (vtable kPreviewPageVtable at +76) shows two preview sprites
// (+116, +120; each one's child at +92 has a show byte at +76) from its first frame (state
// +92: 0 -> 1). Our page hides them and skips that first-frame step.
void PreviewPicturesHidden()
{
  FakeRam ram = UsRam();
  FakeRows rows;
  RecompOptionsMenu::State st;
  st.OnSetScreen("GRSEAF", 0x05, false, ram.Mem(), rows.Rows());
  const std::uint32_t page = US::kTitleScanBase + 0x37400, title = US::kTitleScanBase + 0x41CC0;
  const std::uint32_t sprite[2] = {US::kTitleScanBase + 0x42940, US::kTitleScanBase + 0x42F80};
  const std::uint32_t child[2] = {US::kTitleScanBase + 0x60000, US::kTitleScanBase + 0x61000};
  ram.words[page + 76] = US::kPreviewPageVtable;
  ram.words[page + 92] = 0;
  ram.words[page + 96] = title;
  ram.words[page + 116] = sprite[0];
  ram.words[page + 120] = sprite[1];
  for (int i = 0; i < 2; ++i)
  {
    ram.words[sprite[i] + 92] = child[i];
    ram.words[child[i] + 76] = 0x01ABCDEF;
  }
  ram.words[US::kLevel2List] = RecompOptionsMenu::kListAddr;
  ram.words[US::kLevel2Cursor] = 3u << 16;
  st.OnSetScreen("GRSEAF", US::kScreenRatioScreen, false, ram.Mem(), rows.Rows());
  Check(ram.words[child[0] + 76] == 0x00ABCDEF && ram.words[child[1] + 76] == 0x00ABCDEF,
        "both previews hidden, the rest of the word kept");
  Check(ram.words[page + 92] == 1, "first-frame show step skipped");
}

void ExitAppliesAndRestores()
{
  FakeRam ram = UsRam();
  FakeRows rows;
  RecompOptionsMenu::State st;
  st.OnSetScreen("GRSEAF", 0x05, false, ram.Mem(), rows.Rows());
  ram.words[US::kLevel2List] = RecompOptionsMenu::kListAddr;
  ram.words[US::kLevel2Cursor] = 3u << 16;
  st.OnSetScreen("GRSEAF", US::kScreenRatioScreen, false, ram.Mem(), rows.Rows());
  ram.words[US::kScreenWord] = US::kScreenRatioScreen;
  // The player moves row 1 (Anti-Aliasing) from 2 to 0 on the page.
  const auto img = BuildPage(ThreeRows(), RecompOptionsMenu::kPageBase, ScreenRatioTemplate());
  ram.words[img.storage_addrs[1]] = 0;
  st.OnSetScreen("GRSEAF", 0, false, ram.Mem(), rows.Rows());
  Check(!st.Open(), "closed");
  Check(ram.words[US::kScreenRatioElementsPtr] == US::kScreenRatioElements, "game list restored");
  Check(ram.words[US::kMessageBanks + US::kMessageBankStride * 1 + 4 * US::kPageBank] ==
            RecompOptionsMenu::kEntryBankAddr,
        "page bank swapped back to the entry bank");
  Check(ram.words[US::kScreenRatioStruct] == US::kScreenRatioTitle, "Screen Ratio title restored");
  Check(rows.applies == 1 && rows.opened == std::vector<int>({1, 2, 0}) &&
            rows.closed == std::vector<int>({1, 0, 0}),
        "apply gets opened and closed indexes");
}
}  // namespace

// --- Audio Settings: an item on the game's Sound Settings page and in the pause.
void SeedSound(FakeRam& ram)
{
  const std::uint32_t list[8][4] = {
      {0xC, 0x802A2E68, 0x02000000, 1}, {0xC, 0x80287B50, 0x02000000, 1},
      {0xC, 0x80287BA8, 0x02000000, 1}, {0xC, 0x80287C00, 0x02000000, 1},
      {0xC, 0x80287C58, 0x02000000, 1}, {5, 0x802815F0, 0x05000003, 1},
      {9, US::kExitItem, 0x0100004A, 1}, {0xF, 0, 0, 0}};
  for (std::uint32_t e = 0; e < 8; ++e)
    for (std::uint32_t k = 0; k < 4; ++k)
      ram.words[US::kSoundElements + e * 0x20 + 4 * k] = list[e][k];
  ram.words[US::kSoundStruct + 0x74] = 8;
  ram.words[US::kSoundStruct + 0x88] = 0x10 | US::kCountedBit;
  ram.words[US::kSoundStruct + US::kPageHelpOffset] = 0x010000AF;
  ram.writes = 0;
}

void OpenSound(RecompOptionsMenu::State& st, FakeRam& ram, FakeRows& rows)
{
  st.OnSetScreen("GRSEAF", US::kSoundScreen, false, ram.Mem(), rows.Rows());
  ram.words[US::kScreenWord] = US::kSoundScreen;
  st.OnSetPage("GRSEAF", kMenu, US::kSoundStruct, false, ram.Mem(), rows.Rows());
}

void SoundPageGetsAudioItem()
{
  FakeRam ram = UsRam();
  SeedSound(ram);
  FakeRows rows;
  RecompOptionsMenu::State st;
  OpenSound(st, ram, rows);
  const std::uint32_t list = ram.words[US::kSoundElementsPtr];
  Check(list == RecompOptionsMenu::kSoundListAddr, "Sound list repointed to the copy");
  Check(Types(ram, list) == std::vector<std::uint32_t>({0xC, 0xC, 0xC, 0xC, 0xC, 5, US::kElementLink, 9, 0xF}),
        "audio item before EXIT");
  const std::uint32_t item = list + 6 * 0x20;
  Check(ram.words[item + 4] == RecompOptionsMenu::kAudioStructAddr, "item opens the audio page");
  Check(ram.words[item + 8] == RecompOptionsPages::MessageId(US::kEntryBank, 5), "item label 'Audio Settings'");
  for (std::uint32_t e = 0; e < 6; ++e)
    for (std::uint32_t k = 0; k < 8; ++k)
      Check(ram.words[list + e * 0x20 + 4 * k] == ram.words[US::kSoundElements + e * 0x20 + 4 * k],
            "game elements copied unchanged");
  Check(ram.words[US::kSoundStruct + 0x74] == 0 &&
            (ram.words[US::kSoundStruct + 0x88] & US::kCountedBit) == 0,
        "the game recounts its page");
  Check(ram.words[RecompOptionsMenu::kAudioStructAddr + US::kPageHelpOffset] ==
            RecompOptionsPages::MessageId(US::kEntryBank, 4),
        "item help is ours");
  Check(ram.words[US::kSoundStruct + US::kPageHelpOffset] == 0x010000AF, "Sound page help kept");
  const auto texts = RecompOptionsMenu::EntryTexts();
  Check(texts.size() >= 5 && texts[4] == "Audio Settings", "entry bank carries the label");
}

void SoundPageRestoredOnLeave()
{
  FakeRam ram = UsRam();
  SeedSound(ram);
  FakeRows rows;
  RecompOptionsMenu::State st;
  OpenSound(st, ram, rows);
  st.OnSetScreen("GRSEAF", 0x05, false, ram.Mem(), rows.Rows());
  ram.words[US::kScreenWord] = 0x05;
  Check(ram.words[US::kSoundElementsPtr] == US::kSoundElements, "game list back");
  Check(ram.words[US::kSoundStruct + 0x74] == 0 &&
            (ram.words[US::kSoundStruct + 0x88] & US::kCountedBit) == 0,
        "the game recounts its own list next time");
  Check(rows.applies == 0 && rows.audio_applies == 0, "nothing applied: our page never opened");
}

void AudioPageOpensWithAudioRows()
{
  FakeRam ram = UsRam();
  SeedSound(ram);
  FakeRows rows;
  RecompOptionsMenu::State st;
  OpenSound(st, ram, rows);
  ram.words[kMenu + US::kMenuPageOffset] = US::kSoundStruct;
  st.OnSetPage("GRSEAF", kMenu, RecompOptionsMenu::kAudioStructAddr, false, ram.Mem(), rows.Rows());
  Check(st.Page() == RecompOptionsMenu::OpenPage::Audio, "audio page open");
  const std::uint32_t ours = RecompOptionsMenu::kAudioStructAddr;
  Check(ram.words[ours + 0x70] == RecompOptionsMenu::kPageBase, "our struct -> our rows");
  const auto img = BuildPage(AudioRows(), RecompOptionsMenu::kPageBase, ScreenRatioTemplate(),
                             RecompOptionsMenu::kAudioTitle, RecompOptionsMenu::EntryTexts());
  Check(ram.words[ours] == img.title_id, "title 'Audio Settings'");
  const std::vector<int> want = {20, 0, 4, 1};
  for (std::size_t i = 0; i < want.size(); ++i)
    Check(ram.words[img.storage_addrs[i]] == static_cast<std::uint32_t>(want[i]), "rows hold current");
}

void AudioExitKeepsOverlayChange()
{
  FakeRam ram = UsRam();
  SeedSound(ram);
  FakeRows rows;
  RecompOptionsMenu::State st;
  OpenSound(st, ram, rows);
  st.OnSetPage("GRSEAF", kMenu, RecompOptionsMenu::kAudioStructAddr, false, ram.Mem(), rows.Rows());
  ram.words[RecompOptionsMenu::kAudioStructAddr + 4] = 2;
  const auto img = BuildPage(AudioRows(), RecompOptionsMenu::kPageBase, ScreenRatioTemplate(),
                             RecompOptionsMenu::kAudioTitle, RecompOptionsMenu::EntryTexts());
  ram.words[img.storage_addrs[2]] = 9;  // the player sets Audio Latency on the page
  ram.words[RecompOptionsMenu::kAudioStructAddr + 4] = US::kPagePoppedBit;  // BACK
  st.OnFrame("GRSEAF", false, ram.Mem(), rows.Rows());
  Check(rows.audio_applies == 1 && rows.applies == 0, "audio applied, video not");
  Check(rows.audio_opened == std::vector<int>({20, 0, 4, 1}) &&
            rows.audio_closed == std::vector<int>({20, 0, 9, 1}),
        "only the changed row differs (an overlay change to Volume meanwhile stands)");
  Check(st.Page() == RecompOptionsMenu::OpenPage::None, "closed");
  Check(ram.words[US::kSoundElementsPtr] == RecompOptionsMenu::kSoundListAddr,
        "still on Sound Settings: our item stays");
}

void PauseGetsBothItems()
{
  FakeRam ram = UsRam();
  SeedPause(ram);
  FakeRows rows;
  RecompOptionsMenu::State st;
  st.OnSetPage("GRSEAF", kMenu, US::kPauseOptionsFirst, false, ram.Mem(), rows.Rows());
  const std::uint32_t list = RecompOptionsMenu::kPauseListAddr;
  Check(ram.words[list + 3 * 0x20 + 4] == RecompOptionsMenu::kPauseStructAddr &&
            ram.words[list + 4 * 0x20 + 4] == RecompOptionsMenu::kAudioStructAddr,
        "VIDEO SETTINGS then AUDIO SETTINGS");
  Check(ram.words[list + 4 * 0x20 + 8] == RecompOptionsPages::MessageId(US::kEntryBank, 5),
        "audio item label");
  st.OnSetPage("GRSEAF", kMenu, RecompOptionsMenu::kAudioStructAddr, false, ram.Mem(), rows.Rows());
  Check(st.Page() == RecompOptionsMenu::OpenPage::Audio && st.PauseOpen(), "pause audio page open");
  st.OnSetPage("GRSEAF", kMenu, US::kPauseOptionsFirst, false, ram.Mem(), rows.Rows());
  Check(rows.audio_applies == 1 && rows.applies == 0, "leaving applies audio");
  st.OnSetPage("GRSEAF", kMenu, RecompOptionsMenu::kPauseStructAddr, false, ram.Mem(), rows.Rows());
  Check(st.Page() == RecompOptionsMenu::OpenPage::Video, "video still opens");
}

void AdoptRecognisesAudioPage()
{
  FakeRows rows;
  // Options path.
  FakeRam ram = UsRam();
  SeedSound(ram);
  RecompOptionsMenu::State a;
  OpenSound(a, ram, rows);
  a.OnSetPage("GRSEAF", kMenu, RecompOptionsMenu::kAudioStructAddr, false, ram.Mem(), rows.Rows());
  ram.words[RecompOptionsMenu::kAudioStructAddr + 4] = 2;
  RecompOptionsMenu::State b;
  ram.writes = 0;
  b.OnStateLoaded(ram.Mem(), rows.Rows());
  Check(ram.writes == 0, "a load writes nothing");
  Check(b.Page() == RecompOptionsMenu::OpenPage::Audio, "audio page adopted (Options)");
  ram.words[RecompOptionsMenu::kAudioStructAddr + 4] = US::kPagePoppedBit;
  b.OnFrame("GRSEAF", false, ram.Mem(), rows.Rows());
  Check(rows.audio_applies == 1 && rows.applies == 0, "its close applies audio");
  b.OnSetScreen("GRSEAF", 0x05, false, ram.Mem(), rows.Rows());
  Check(ram.words[US::kSoundElementsPtr] == US::kSoundElements, "adopted Sound patch restored on leave");

  // Pause path.
  FakeRam p = UsRam();
  SeedPause(p);
  RecompOptionsMenu::State c;
  c.OnSetPage("GRSEAF", kMenu, US::kPauseOptionsFirst, false, p.Mem(), rows.Rows());
  c.OnSetPage("GRSEAF", kMenu, RecompOptionsMenu::kAudioStructAddr, false, p.Mem(), rows.Rows());
  p.words[RecompOptionsMenu::kAudioStructAddr + 4] = 2;
  RecompOptionsMenu::State d;
  d.OnStateLoaded(p.Mem(), rows.Rows());
  Check(d.Page() == RecompOptionsMenu::OpenPage::Audio && d.PauseOpen(), "audio page adopted (pause)");
}

void LockedLeavesSoundPageAlone()
{
  FakeRam ram = UsRam();
  SeedSound(ram);
  FakeRows rows;
  RecompOptionsMenu::State st;
  st.OnSetScreen("GRSEAF", US::kSoundScreen, true, ram.Mem(), rows.Rows());
  st.OnSetPage("GRSEAF", kMenu, US::kSoundStruct, true, ram.Mem(), rows.Rows());
  Check(ram.writes == 0, "locked: zero writes");
  // A list patched earlier (a peer's state, a replay's start) is given back.
  ram.words[US::kSoundElementsPtr] = RecompOptionsMenu::kSoundListAddr;
  st.OnSetPage("GRSEAF", kMenu, US::kSoundStruct, true, ram.Mem(), rows.Rows());
  Check(ram.words[US::kSoundElementsPtr] == US::kSoundElements, "locked: game list given back");
}

void LayoutFitsFreeRam()
{
  using namespace RecompOptionsMenu;
  const std::uint32_t end = kPageEnd;
  Check(kEntryBankAddr + BuildBank(EntryTexts(), kEntryBankAddr).size() <= kQuitMainWord,
        "entry bank before our two quit words and the pause list");
  Check(kPauseListAddr + kPauseListSize <= kPauseStructAddr && kPauseStructAddr + US::kPageStructSize <= kAudioStructAddr &&
            kAudioStructAddr + US::kPageStructSize <= kSoundListAddr &&
            kSoundListAddr + (US::kSoundListElements + 2) * US::kElementStride <= kPageBase,
        "fixed blocks in order, no overlap");
  Check(kQuitListAddr == kSoundListAddr &&
            (US::kPauseMainMaxElements + 2) * US::kElementStride <= kSoundListSize,
        "a pause main copy fits the Sound slot");
  Check(kConfirmStructAddr == kPageBase && kQuitStructAddr + US::kPageStructSize <= end,
        "confirm page in the page area");
  const auto audio = BuildPage(AudioRows(), kPageBase, ScreenRatioTemplate(), kAudioTitle, EntryTexts());
  Check(kPageBase + audio.bytes.size() <= end, "41-value latency page fits");
  // The Video page moved up with the new blocks: 13 long rows with 8 long values each (more
  // than the real page) still fit.
  std::vector<RowSpec> video;
  for (int i = 0; i < 13; ++i)
    video.push_back({"Anisotropic Filter",
                     {"8x  5120x4224", "7x  4480x3696", "6x  3840x3168", "5x  3200x2640",
                      "4x  2560x2112", "3x  1920x1584", "2x  1280x1056", "1x  640x528"},
                     "Rendering resolution. Higher is sharper and slower.", 0});
  const auto big = BuildPage(video, kPageBase, ScreenRatioTemplate(), kPageTitle, EntryTexts());
  Check(kPageBase + big.bytes.size() <= end, "worst-case Video page fits");
}

// Sound Settings keeps one title object across its page and ours: "Audio Settings" while our
// page is up, "Sound Settings" again after BACK.
void SoundTitleSwappedAndRestored()
{
  FakeRam ram = UsRam();
  SeedSound(ram);
  const std::uint32_t obj = US::kTitleScanBase + 0x41CC0;
  const std::uint32_t sound[4] = {0x536F756E, 0x64205365, 0x7474696E, 0x67730000};  // "Sound Settings"
  ram.words[obj + 76] = US::kTitleTextVtable;
  for (std::uint32_t k = 0; k < 4; ++k)
    ram.words[obj + 80 + 4 * k] = sound[k];
  FakeRows rows;
  RecompOptionsMenu::State st;
  OpenSound(st, ram, rows);
  Check(ram.words[obj + 80] == sound[0], "Sound page keeps its title");
  st.OnSetPage("GRSEAF", kMenu, RecompOptionsMenu::kAudioStructAddr, false, ram.Mem(), rows.Rows());
  Check(ram.words[obj + 80] == 0x41756469 && ram.words[obj + 92] == 0x67730000,  // "Audi" .. "gs"
        "our page: \"Audio Settings\"");
  ram.words[RecompOptionsMenu::kAudioStructAddr + 4] = US::kPagePoppedBit;
  st.OnFrame("GRSEAF", false, ram.Mem(), rows.Rows());
  for (std::uint32_t k = 0; k < 4; ++k)
    Check(ram.words[obj + 80 + 4 * k] == sound[k], "back: \"Sound Settings\" again");
}

// A state loaded with our item showing (not our page): the item must still open our page.
void AdoptKeepsItemsWorking()
{
  FakeRows rows;
  FakeRam ram = UsRam();
  SeedSound(ram);
  RecompOptionsMenu::State a;
  OpenSound(a, ram, rows);
  RecompOptionsMenu::State b;  // a fresh launch loading that state
  b.OnStateLoaded(ram.Mem(), rows.Rows());
  b.OnSetPage("GRSEAF", kMenu, RecompOptionsMenu::kAudioStructAddr, false, ram.Mem(), rows.Rows());
  Check(b.Page() == RecompOptionsMenu::OpenPage::Audio && b.Open() && !b.PauseOpen(),
        "Sound item opens the audio page after a load");
  Check(ram.words[RecompOptionsMenu::kAudioStructAddr + 0x70] == RecompOptionsMenu::kPageBase,
        "our rows, not a nested Sound page");

  // The pause: visit Sound first (stale parent), then load a state on the pause OPTIONS page.
  FakeRam p = UsRam();
  SeedPause(p);
  RecompOptionsMenu::State c;
  c.OnSetPage("GRSEAF", kMenu, US::kPauseOptionsFirst, false, p.Mem(), rows.Rows());
  b.OnStateLoaded(p.Mem(), rows.Rows());
  b.OnSetPage("GRSEAF", kMenu, RecompOptionsMenu::kAudioStructAddr, false, p.Mem(), rows.Rows());
  Check(b.Page() == RecompOptionsMenu::OpenPage::Audio && b.PauseOpen() && !b.Open(),
        "pause audio item after a load: the pause is the parent");
  RecompOptionsMenu::State d;
  d.OnStateLoaded(p.Mem(), rows.Rows());
  d.OnSetPage("GRSEAF", kMenu, RecompOptionsMenu::kPauseStructAddr, false, p.Mem(), rows.Rows());
  Check(d.Page() == RecompOptionsMenu::OpenPage::Video && d.PauseOpen(), "pause video item after a load");
}

// --- QUIT GAME: last on every pause main page, behind a copy of the game's EXIT confirm.
constexpr std::uint32_t kMainStruct = 0x80700000;  // the setter is handed it (not static data)
namespace RM = RecompOptionsMenu;
using RecompOptionsPages::MessageId;

std::vector<std::uint32_t> Element(FakeRam& ram, std::uint32_t list, std::uint32_t k)
{
  std::vector<std::uint32_t> e;
  for (std::uint32_t w = 0; w < 8; ++w)
    e.push_back(ram.words[list + k * US::kElementStride + 4 * w]);
  return e;
}

void OpenMain(RM::State& st, FakeRam& ram, FakeRows& rows, std::uint32_t list)
{
  ram.words[kMainStruct + US::kPageElementsOffset] = list;
  st.OnSetPage("GRSEAF", kMenu, kMainStruct, false, ram.Mem(), rows.Rows());
}

void PauseMainGetsQuitItem()
{
  FakeRam ram = UsRam();
  SeedPauseMain(ram);
  FakeRows rows;
  RM::State st;
  const std::uint32_t list = US::kPauseMainLists[0];
  OpenMain(st, ram, rows, list);
  Check(ram.words[kMainStruct + US::kPageElementsOffset] == RM::kQuitListAddr, "main page -> our copy");
  // Header row, CLOSE, COMMAND LIST, OPTIONS, EXIT (the list the Deck showed, 2026-12-17).
  for (std::uint32_t k = 0; k < 5; ++k)
    Check(Element(ram, RM::kQuitListAddr, k) == Element(ram, list, k), "game elements unchanged");
  Check(Element(ram, RM::kQuitListAddr, 5) ==
            std::vector<std::uint32_t>{8, RM::kConfirmStructAddr, MessageId(US::kEntryBank, 6), 1, 0, 0, 0, 0},
        "QUIT GAME link last");
  Check(ram.words[RM::kQuitListAddr + 6 * US::kElementStride] == US::kElementEnd, "then the end");
  Check(ram.words[RM::kQuitOriginalWord] == list && ram.words[RM::kQuitMainWord] == kMainStruct,
        "original and page recorded in RAM");
  Check(RM::EntryTexts().size() == 8 && RM::EntryTexts()[5] == "Quit Game" &&
            RM::EntryTexts()[6] == "Quit Game" && RM::EntryTexts()[7] == "Close the game.",
        "quit texts are entry ids 6-8");
}

void PauseMainEveryList()
{
  for (const std::uint32_t list : US::kPauseMainLists)
  {
    FakeRam ram = UsRam();
    SeedPauseMain(ram);
    FakeRows rows;
    RM::State st;
    OpenMain(st, ram, rows, list);
    std::uint32_t n = 0;
    while (ram.words[list + n * US::kElementStride] != US::kElementEnd)
      ++n;
    for (std::uint32_t k = 0; k < n; ++k)
      Check(Element(ram, RM::kQuitListAddr, k) == Element(ram, list, k), "every list: elements kept");
    Check(ram.words[RM::kQuitListAddr + n * US::kElementStride + 4] == RM::kConfirmStructAddr,
          "every list: QUIT GAME last");
    Check(ram.words[RM::kQuitListAddr + (n + 1) * US::kElementStride] == US::kElementEnd, "every list: end");
  }
}

void OpenConfirm(RM::State& st, FakeRam& ram, FakeRows& rows)
{
  OpenMain(st, ram, rows, US::kPauseMainLists[0]);
  st.OnSetPage("GRSEAF", kMenu, RM::kConfirmStructAddr, false, ram.Mem(), rows.Rows());
}

void QuitConfirmOpens()
{
  FakeRam ram = UsRam();
  SeedPauseMain(ram);
  FakeRows rows;
  RM::State st;
  OpenConfirm(st, ram, rows);
  Check(st.Page() == RM::OpenPage::Quit, "confirm page is ours");
  const std::uint32_t l = ram.words[RM::kConfirmStructAddr + US::kPageElementsOffset];
  Check(l == RM::kConfirmListAddr, "confirm list");
  Check(Element(ram, l, 0) == Element(ram, US::kExitConfirmLists[0], 0), "the game's header");
  Check(Element(ram, l, 1) == std::vector<std::uint32_t>{8, RM::kQuitStructAddr, 0x71, 1, 0, 0, 0, 0},
        "YES links to the quit struct");
  Check(Element(ram, l, 2) == Element(ram, US::kExitConfirmLists[0], 2), "the game's NO");
  Check(ram.words[l + 3 * US::kElementStride] == US::kElementEnd, "end");
  Check(ram.words[RM::kConfirmStructAddr] == MessageId(US::kEntryBank, 7), "title Quit Game");
  Check(ram.words[RM::kConfirmStructAddr + US::kPageHelpOffset] == MessageId(US::kEntryBank, 8), "help");
  Check(!st.QuitRequested(), "nothing requested yet");
}

// The game's bank 0 (language 1, English) at a fake address: the confirm asks its entry 2.
constexpr std::uint32_t kFakeBank2 = 0x80600000;
void SeedBank2(FakeRam& ram, const std::vector<std::string>& texts)
{
  const auto bytes = RecompOptionsPages::BuildBank(texts, kFakeBank2);
  for (std::size_t o = 0; o < bytes.size() + 3; o += 4)
  {
    std::uint32_t v = 0;
    for (std::size_t b = 0; b < 4; ++b)
      v = (v << 8) | (o + b < bytes.size() ? bytes[o + b] : 0);
    ram.words[kFakeBank2 + static_cast<std::uint32_t>(o)] = v;
  }
  ram.words[US::kMessageLanguage] = 1;
  ram.words[US::kMessageBanks + US::kMessageBankStride * 1 + 4 * 0] = kFakeBank2;
}
std::string GuestString(FakeRam& ram, std::uint32_t a)
{
  std::string out;
  for (;; ++a)
  {
    const std::uint32_t w = ram.words.count(a & ~3u) ? ram.words[a & ~3u] : 0;
    const char c = static_cast<char>((w >> (8 * (3 - (a & 3)))) & 0xFF);
    if (c == 0 || out.size() > 200)
      return out;
    out += c;
  }
}
std::uint32_t Bank2String(FakeRam& ram, std::uint32_t index)  // strings follow the offset table
{
  const auto le = [&](std::uint32_t a) {
    const std::uint32_t w = ram.words[a];
    return (w >> 24) | ((w >> 8) & 0xFF00) | ((w << 8) & 0xFF0000) | (w << 24);
  };
  const std::uint32_t count = le(kFakeBank2 + 4);
  return kFakeBank2 + 8 + 4 * count + le(kFakeBank2 + 8 + 4 * (index - 1));
}

// The confirm's question is drawn by the game as message id 2 (bank 0 entry 2): ours
// while the confirm is up ("Return to the Title Screen?" on the Deck, 2026-12-17), the game's after.
void QuitConfirmAsksOurQuestion()
{
  FakeRam ram = UsRam();
  SeedPauseMain(ram);
  SeedBank2(ram, {"Close this menu.", "Return to the Title Screen?", "Other"});
  const std::uint32_t q = Bank2String(ram, 2);
  Check(GuestString(ram, q) == "Return to the Title Screen?", "fake bank reads back");
  FakeRows rows;
  RM::State st;
  OpenConfirm(st, ram, rows);
  Check(GuestString(ram, q) == "Quit the game?", "our question while the confirm is up");
  Check(GuestString(ram, Bank2String(ram, 1)) == "Close this menu." &&
            GuestString(ram, Bank2String(ram, 3)) == "Other",
        "the other texts untouched");
  ram.words[RM::kConfirmStructAddr + US::kPageStateOffset] |= US::kPagePoppedBit;
  st.OnFrame("GRSEAF", false, ram.Mem(), rows.Rows());
  Check(GuestString(ram, q) == "Return to the Title Screen?", "the game's question back after NO");
  Check(GuestString(ram, Bank2String(ram, 3)) == "Other", "and its neighbour");

  // Reopened, then a savestate with it up is loaded into a fresh session: closing still restores.
  OpenConfirm(st, ram, rows);
  RM::State fresh;
  fresh.OnStateLoaded(ram.Mem(), rows.Rows());
  ram.words[RM::kConfirmStructAddr + US::kPageStateOffset] |= US::kPagePoppedBit;
  fresh.OnFrame("GRSEAF", false, ram.Mem(), rows.Rows());
  Check(GuestString(ram, q) == "Return to the Title Screen?", "restored after a state load");
}

void QuitQuestionTooShortLeftAlone()
{
  FakeRam ram = UsRam();
  SeedPauseMain(ram);
  SeedBank2(ram, {"First", "Quit?"});
  FakeRows rows;
  RM::State st;
  OpenConfirm(st, ram, rows);
  Check(st.Page() == RM::OpenPage::Quit, "the confirm still opens");
  Check(GuestString(ram, Bank2String(ram, 2)) == "Quit?", "a shorter text is never overrun");
  SeedBank2(ram, {"Return to the Title Screen?"});  // no entry 2
  RM::State st2;
  OpenConfirm(st2, ram, rows);
  Check(GuestString(ram, Bank2String(ram, 1)) == "Return to the Title Screen?", "out of range: untouched");
}

void LockedRestoresQuestion()
{
  FakeRam ram = UsRam();
  SeedPauseMain(ram);
  SeedBank2(ram, {"Close this menu.", "Return to the Title Screen?"});
  FakeRows rows;
  RM::State st;
  OpenConfirm(st, ram, rows);
  Check(GuestString(ram, Bank2String(ram, 2)) == "Quit the game?", "ours before the locked page");
  RM::State locked;  // e.g. a savestate with the confirm up, loaded into a replay
  locked.OnSetPage("GRSEAF", kMenu, kMainStruct, true, ram.Mem(), rows.Rows());
  Check(GuestString(ram, Bank2String(ram, 2)) == "Return to the Title Screen?", "locked: the game's text back");
}

// ---- MODE SELECT: EXIT GAME, then a one-item QUIT GAME level as the confirm.
constexpr std::uint32_t kR13 = 0x80400000;  // any: the level index sits at r13 + kModeLevelIndexR13
std::uint32_t LevelIndexAddr() { return kR13 + static_cast<std::uint32_t>(US::kModeLevelIndexR13); }
FakeRam ModeSelectRam()
{
  FakeRam ram = UsRam();
  for (const auto& [addr, value] : kModeSelectDisc)
    ram.words[addr] = value;
  ram.words[US::kModeLevels] = 4;  // min 0, max 4 (the set-up's constant)
  ram.words[US::kModeLevels + 4] = 0;
  ram.words[US::kModeLevels + 12] = US::kModeSelectList;
  ram.words[LevelIndexAddr()] = 0;
  ram.writes = 0;
  return ram;
}
std::uint32_t Entry(std::uint32_t list, std::uint32_t k, std::uint32_t w)
{
  return list + k * US::kModeEntryStride + 4 * w;
}
// Press A with the cursor at `cursor` on level `level` (whose list is `list`).
void Press(RM::State& st, FakeRam& ram, std::uint32_t level, std::uint32_t list, std::uint32_t cursor,
           std::uint32_t buttons = 0x40)
{
  ram.words[LevelIndexAddr()] = level;
  ram.words[US::kModeLevels + US::kModeLevelStride * level + 4] = cursor << 16;
  ram.words[US::kModeLevels + US::kModeLevelStride * level + 12] = list;
  ram.words[US::kModeButtons] = buttons;
  st.OnModeSelectInput("GRSEAF", false, ram.Mem(), kR13);
}

void ModeSelectGetsExitEntry()
{
  FakeRam ram = ModeSelectRam();
  const FakeRam disc = ram;
  FakeRows rows;
  RM::State st;
  Check(st.OnModeSelectInit("GRSEAF", false, ram.Mem(), rows.Rows()), "set-up patched");
  Check(ram.words[US::kModeSelectTable] == RM::kArcadeCopyAddr, "Arcade list moved");
  for (std::uint32_t a = 0; a < US::kArcadeListBytes; a += 4)
    Check(ram.words[RM::kArcadeCopyAddr + a] == disc.words.at(US::kArcadeList + a), "Arcade copy word for word");
  const std::uint32_t e = US::kModeSelectList + US::kModeSelectEntries * US::kModeEntryStride;
  const std::uint32_t want[7] = {RM::kExitLabelAddr, RM::kModeExitAction << 16, MessageId(US::kEntryBank, 8), 0,
                                 0x10000, US::kModeAlwaysVisible, 0};
  for (std::uint32_t w = 0; w < 7; ++w)
    Check(ram.words[e + 4 * w] == want[w], "EXIT GAME entry");
  for (std::uint32_t w = 0; w < 7; ++w)
    Check(ram.words[US::kArcadeList + 4 * w] == 0, "then the end");
  Check(GuestString(ram, RM::kExitLabelAddr) == "Exit Game", "its label");
  Check((ram.words[US::kModeLevels] & 0xFFFF) == 5 && (ram.words[US::kModeLevels] >> 16) == 0, "top max 4 -> 5");
  for (std::uint32_t k = 0; k < US::kModeSelectEntries; ++k)
    for (std::uint32_t w = 0; w < 7; ++w)
      Check(ram.words[Entry(US::kModeSelectList, k, w)] == disc.words.at(Entry(US::kModeSelectList, k, w)),
            "the game's five entries unchanged");
  // Again (MODE SELECT entered a second time): same RAM, the copy is not re-copied from our list.
  ram.words[US::kModeLevels] = 4;
  const FakeRam once = ram;
  st.OnModeSelectInit("GRSEAF", false, ram.Mem(), rows.Rows());
  ram.words[US::kModeLevels] = 4;
  Check(ram.words == once.words, "idempotent");
}

void ModeSelectExitOpensQuitLevel()
{
  FakeRam ram = ModeSelectRam();
  FakeRows rows;
  RM::State st;
  st.OnModeSelectInit("GRSEAF", false, ram.Mem(), rows.Rows());
  const std::uint32_t e = US::kModeSelectList + US::kModeSelectEntries * US::kModeEntryStride;
  Press(st, ram, 0, US::kModeSelectList, 5);
  Check(ram.words[e + 4] == US::kOptionsSlot << 16, "EXIT GAME pushes the borrowed slot");
  Check(ram.words[US::kModeSelectTable + 4 * US::kOptionsSlot] == RM::kQuitLevelListAddr, "slot -> our level");
  const std::uint32_t want[7] = {RM::kQuitLabelAddr, RM::kModeQuitAction << 16, MessageId(US::kEntryBank, 8), 0,
                                 0x10000, US::kModeAlwaysVisible, 0};
  for (std::uint32_t w = 0; w < 7; ++w)
    Check(ram.words[Entry(RM::kQuitLevelListAddr, 0, w)] == want[w], "QUIT GAME entry");
  Check(ram.words[Entry(RM::kQuitLevelListAddr, 1, 0)] == 0, "one entry");
  Check(GuestString(ram, RM::kQuitLabelAddr) == "Quit Game", "its label");
  Check(!st.QuitRequested(), "no quit from EXIT GAME alone");
  Check(ram.words[US::kModeButtons] == 0x40, "the press goes on to the game (it pushes)");
  // Next frame (the game has pushed, now on level 1): the slot and the action go back.
  Press(st, ram, 1, RM::kQuitLevelListAddr, 0, 0);
  Check(ram.words[US::kModeSelectTable + 4 * US::kOptionsSlot] == US::kOptionsList, "Options slot back");
  Check(ram.words[e + 4] == RM::kModeExitAction << 16, "EXIT GAME action back");
  Check(!st.QuitRequested(), "still no quit");
}

void ModeSelectQuitConfirms()
{
  FakeRam ram = ModeSelectRam();
  FakeRows rows;
  RM::State st;
  st.OnModeSelectInit("GRSEAF", false, ram.Mem(), rows.Rows());
  Press(st, ram, 0, US::kModeSelectList, 5);
  Press(st, ram, 1, RM::kQuitLevelListAddr, 0, 0x400 | 0x1);  // START, and some other bit
  Check(st.QuitRequested(), "QUIT GAME confirmed");
  Check(!st.QuitRequested(), "once");
  Check(ram.words[US::kModeButtons] == 0x1, "the press is taken from the game (no mode starts)");
}

void ModeSelectOtherEntriesUntouched()
{
  FakeRam ram = ModeSelectRam();
  FakeRows rows;
  RM::State st;
  st.OnModeSelectInit("GRSEAF", false, ram.Mem(), rows.Rows());
  const FakeRam before = ram;
  Press(st, ram, 0, US::kModeSelectList, 4);  // Options
  Press(st, ram, 1, US::kOptionsList, 0);     // Game Settings
  Press(st, ram, 0, US::kModeSelectList, 5, 0x200);  // not a confirm
  FakeRam expect = before;
  ram.words.erase(US::kModeButtons);
  expect.words.erase(US::kModeButtons);
  for (auto* r : {&ram, &expect})
    for (std::uint32_t k = 0; k < 32; k += 4)
      r->words.erase(US::kModeLevels + k);
  ram.words.erase(LevelIndexAddr());
  expect.words.erase(LevelIndexAddr());
  Check(ram.words == expect.words, "other entries, levels and buttons: nothing written");
  Check(!st.QuitRequested(), "and no quit");
}

void ModeSelectLockedGivesBack()
{
  FakeRam ram = ModeSelectRam();
  const FakeRam disc = ram;
  FakeRows rows;
  RM::State st;
  st.OnModeSelectInit("GRSEAF", false, ram.Mem(), rows.Rows());
  Press(st, ram, 0, US::kModeSelectList, 5);  // mid-borrow, then a state goes to a replay
  ram.words[US::kModeLevels] = 5;
  ram.words[US::kModeLevels + 4] = 5u << 16;
  RM::State locked;
  locked.OnModeSelectInit("GRSEAF", true, ram.Mem(), rows.Rows());
  for (std::uint32_t a = US::kModeSelectList; a < US::kArcadeList + US::kArcadeListBytes; a += 4)
    Check(ram.words[a] == disc.words.at(a), "locked: the game's lists back word for word");
  for (std::uint32_t k = 0; k < US::kModeSelectSlots; ++k)  // slot 9 is Video Settings' Display list
    if (k != US::kDisplayListIndex)
      Check(ram.words[US::kModeSelectTable + 4 * k] == disc.words.at(US::kModeSelectTable + 4 * k), "and its table");
  Check(ram.words[US::kModeLevels] == 4 && (ram.words[US::kModeLevels + 4] >> 16) == 4, "max 4, cursor on Options");
  const FakeRam after = ram;
  ram.words[US::kModeButtons] = 0x40;
  locked.OnModeSelectInput("GRSEAF", true, ram.Mem(), kR13);
  ram.words[US::kModeButtons] = after.words.count(US::kModeButtons) ? after.words.at(US::kModeButtons) : 0;
  Check(ram.words == after.words && !locked.QuitRequested(), "locked input: nothing");
  // An unpatched set-up in a locked session writes nothing.
  FakeRam clean = ModeSelectRam();
  RM::State l2;
  Check(!l2.OnModeSelectInit("GRSEAF", true, clean.Mem(), rows.Rows()) && clean.writes == 0, "clean + locked: no writes");
}

void ModeSelectOtherDisc()
{
  FakeRam ram = ModeSelectRam();
  FakeRows rows;
  RM::State st;
  st.OnModeSelectInit("GRSJAF", false, ram.Mem(), rows.Rows());
  ram.words[US::kModeButtons] = 0x40;
  ram.writes = 0;
  st.OnModeSelectInput("GRSJAF", false, ram.Mem(), kR13);
  Check(ram.writes == 0 && ram.words[US::kModeSelectTable] == US::kArcadeList, "other discs: nothing");
}

void ModeSelectAfterStateLoad()
{
  FakeRam ram = ModeSelectRam();
  FakeRows rows;
  RM::State st;
  st.OnModeSelectInit("GRSEAF", false, ram.Mem(), rows.Rows());
  Press(st, ram, 0, US::kModeSelectList, 5);
  RM::State fresh;  // a savestate taken on the QUIT GAME level, loaded into a new session
  fresh.OnStateLoaded(ram.Mem(), rows.Rows());
  Press(fresh, ram, 1, RM::kQuitLevelListAddr, 0);
  Check(fresh.QuitRequested(), "QUIT GAME works from RAM alone");
  Check(ram.words[US::kModeSelectTable + 4 * US::kOptionsSlot] == US::kOptionsList, "and the slot went back");
}

void ModeSelectLayout()
{
  const std::uint32_t end = US::kFreeRamBase;
  Check(RM::kModeSelectBase + RM::kModeSelectSize == end && RM::kPageEnd == US::kFreeRamBase + US::kFreeRamSize,
        "MODE SELECT block just below free RAM; the page area keeps the window");
  Check(RM::kArcadeCopyAddr + US::kArcadeListBytes <= RM::kQuitLevelListAddr &&
            RM::kQuitLevelListAddr + 2 * US::kModeEntryStride <= RM::kExitLabelAddr &&
            RM::kExitLabelAddr + 16 <= RM::kQuitLabelAddr && RM::kQuitLabelAddr + 16 <= end,
        "its parts in order");
}

void QuitYesRequestsOnce()
{
  FakeRam ram = UsRam();
  SeedPauseMain(ram);
  FakeRows rows;
  RM::State st;
  OpenConfirm(st, ram, rows);
  st.OnSetPage("GRSEAF", kMenu, RM::kQuitStructAddr, false, ram.Mem(), rows.Rows());
  Check(st.QuitRequested(), "YES requests the quit");
  Check(!st.QuitRequested(), "once");
}

void QuitNoRequestsNothing()
{
  FakeRam ram = UsRam();
  SeedPauseMain(ram);
  FakeRows rows;
  RM::State st;
  OpenConfirm(st, ram, rows);
  ram.words[RM::kConfirmStructAddr + US::kPageStateOffset] |= US::kPagePoppedBit;
  st.OnFrame("GRSEAF", false, ram.Mem(), rows.Rows());
  Check(st.Page() == RM::OpenPage::None, "NO closes the confirm");
  st.OnSetPage("GRSEAF", kMenu, RM::kQuitStructAddr, false, ram.Mem(), rows.Rows());
  Check(!st.QuitRequested(), "no request after NO");
}

void QuitStructWithoutConfirmIgnored()
{
  FakeRam ram = UsRam();
  SeedPauseMain(ram);
  FakeRows rows;
  RM::State st;
  OpenMain(st, ram, rows, US::kPauseMainLists[0]);
  st.OnSetPage("GRSEAF", kMenu, RM::kQuitStructAddr, false, ram.Mem(), rows.Rows());
  Check(!st.QuitRequested(), "the quit struct alone requests nothing");
}

void LockedGivesPauseMainBack()
{
  FakeRam ram = UsRam();
  SeedPauseMain(ram);
  FakeRows rows;
  RM::State st;
  OpenMain(st, ram, rows, US::kPauseMainLists[4]);
  RM::State peer;
  ram.writes = 0;
  peer.OnSetPage("GRSEAF", kMenu, kMainStruct, true, ram.Mem(), rows.Rows());
  Check(ram.words[kMainStruct + US::kPageElementsOffset] == US::kPauseMainLists[4], "locked: the game's list back");
  ram.words[kMainStruct + US::kPageElementsOffset] = US::kPauseMainLists[4];
  ram.writes = 0;
  peer.OnSetPage("GRSEAF", kMenu, kMainStruct, true, ram.Mem(), rows.Rows());
  Check(ram.writes == 0, "locked: an unpatched main page gets no writes");
}

void AdoptQuitConfirm()
{
  FakeRam ram = UsRam();
  SeedPauseMain(ram);
  FakeRows rows;
  RM::State st;
  OpenConfirm(st, ram, rows);
  RM::State b;
  b.OnStateLoaded(ram.Mem(), rows.Rows());
  Check(b.Page() == RM::OpenPage::Quit, "adopts the confirm");
  b.OnSetPage("GRSEAF", kMenu, RM::kQuitStructAddr, false, ram.Mem(), rows.Rows());
  Check(b.QuitRequested(), "YES after a load");

  FakeRam ram2 = UsRam();
  SeedPauseMain(ram2);
  RM::State c;
  OpenMain(c, ram2, rows, US::kPauseMainLists[0]);
  RM::State d;
  d.OnStateLoaded(ram2.Mem(), rows.Rows());
  d.OnSetPage("GRSEAF", kMenu, RM::kConfirmStructAddr, false, ram2.Mem(), rows.Rows());
  Check(d.Page() == RM::OpenPage::Quit, "item showing after a load opens the confirm");
}

void OtherDiscNoQuitItem()
{
  FakeRam ram = UsRam();
  SeedPauseMain(ram);
  FakeRows rows;
  RM::State st;
  ram.words[kMainStruct + US::kPageElementsOffset] = US::kPauseMainLists[0];
  ram.writes = 0;
  st.OnSetPage("GRSJAF", kMenu, kMainStruct, false, ram.Mem(), rows.Rows());
  Check(ram.writes == 0, "other disc: nothing written");
}

int main()
{
  BuildPageRecordsAreBigEndianAndStrided();
  BuildPageCarriesMessageBank();
  BuildBankReadsBack();
  BuildPageStoresCurrentIndex();
  BuildPageEndsWithExitThenTerminator();
  BuildPageFitsInFreeRam();
  ValueNamesFitRowWidth();
  NoWritesWhenDolDiffers();
  NoWritesForOtherDiscs();
  EntryAbsentUnderNetplayAndReplay();
  InstallAddsFourthDisplayEntry();
  OpenSwapsOnlyForOurItem();
  ExitAppliesAndRestores();
  TitleObjectRewritten();
  CachedCountResetBothWays();
  PreviewPicturesHidden();
  GameScreenRatioCloseReportsChoice();
  GameScreenRatioLockedHelp();
  PausePushAddsVideoItem();
  PausePushRebuildsFromOriginal();
  PauseOurPageBuiltOnPush();
  PauseLeaveApplies();
  PauseNothingWhenLockedOrForeign();
  PauseBackDetectedByFrame();
  PauseItemHelpIsOurs();
  GameDialogueBanksUntouched();
  PageBankKeepsEntryTexts();
  InstallOnPatchedRam();
  StateLoadFollowsRam();
  PauseLongestListFits();
  PauseLockedRestoresPatchedList();
  GameRatioReportsOnlyAChange();
  PauseFrameLockedWritesNothing();
  SoundPageGetsAudioItem();
  SoundPageRestoredOnLeave();
  AudioPageOpensWithAudioRows();
  AudioExitKeepsOverlayChange();
  PauseGetsBothItems();
  AdoptRecognisesAudioPage();
  LockedLeavesSoundPageAlone();
  LayoutFitsFreeRam();
  SoundTitleSwappedAndRestored();
  AdoptKeepsItemsWorking();
  PauseMainFactsMatchDisc();
  PauseMainGetsQuitItem();
  QuitConfirmAsksOurQuestion();
  ModeSelectGetsExitEntry();
  ModeSelectExitOpensQuitLevel();
  ModeSelectQuitConfirms();
  ModeSelectOtherEntriesUntouched();
  ModeSelectLockedGivesBack();
  ModeSelectOtherDisc();
  ModeSelectAfterStateLoad();
  ModeSelectLayout();
  QuitQuestionTooShortLeftAlone();
  LockedRestoresQuestion();
  PauseMainEveryList();
  QuitConfirmOpens();
  QuitYesRequestsOnce();
  QuitNoRequestsNothing();
  QuitStructWithoutConfirmIgnored();
  LockedGivesPauseMainBack();
  AdoptQuitConfirm();
  OtherDiscNoQuitItem();
  if (g_failures != 0)
    return 1;
  std::puts("options_pages: ok");
  return 0;
}
