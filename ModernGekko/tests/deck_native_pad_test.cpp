// The Deck's own controls, read directly (src/runtime/deck_native_pad.hpp).
#include "deck_native_pad.hpp"

#include <cstdio>
#include <cstdlib>
#include <string>

namespace {
int g_failures = 0;
void Check(bool ok, const char* what) {
  if (!ok) {
    std::fprintf(stderr, "FAIL: %s\n", what);
    ++g_failures;
  }
}
}  // namespace

int main() {
  using namespace RingOutDeckPad;
  Check(IsDeckSdlPad("SDL/0/Steam Virtual Gamepad"), "Steam's virtual pad is the Deck's");
  Check(IsDeckSdlPad("SDL/0/Steam Deck Controller"), "the Deck pad outside Steam");
  Check(!IsDeckSdlPad("SDL/1/Xbox One S Controller"), "an external pad is not");
  Check(!IsDeckSdlPad("XInput2/0/Virtual core pointer"), "the keyboard is not");
  Check(IsDeckNative("SteamDeck/0/Steam Deck") && !IsDeckNative("SDL/0/Steam Deck Controller"),
        "the native backend");

  // Every line of the default profile (tools/frontend_config.cpp).
  Check(Translate("`Button S`") == "`A`" && Translate("`Button E`") == "`B`" &&
            Translate("`Button W`") == "`X`" && Translate("`Button N`") == "`Y`",
        "face buttons by position");
  Check(Translate("`Shoulder R`") == "`R1`" && Translate("`Start`") == "`Menu`", "Z and Start");
  Check(Translate("`Trigger L`") == "`L2`" && Translate("`Trigger R`") == "`R2`", "analog triggers");
  Check(Translate("`Pad N`") == "`D-Pad Up`" && Translate("`Pad E`") == "`D-Pad Right`", "d-pad");
  Check(Translate("`Left Y+`") == "`Left Stick Y+`" && Translate("`Right X-`") == "`Right Stick X-`",
        "sticks, same sign");
  Check(Translate("`Button S` | `Pad S`") == "`A` | `D-Pad Down`", "an expression with two names");
  Check(Translate("`Unknown`") == "`Unknown`" && Translate("") == "", "unknown names unchanged");
  Check(Translate("`Button S") == "`Button S", "an unclosed quote is left as is");

  // Bare names: how Dolphin writes an all-letter name after a CONTROLS rebind.
  Check(Translate("Start") == "Menu", "a bare SDL name; an all-letter result stays bare");
  Check(Translate("Thumb L") == "Thumb L", "two barewords are not one name");
  Check(Translate("Back | Guide") == "View | Steam", "bare names in an expression");
  Check(Translate("A", To::Sdl) == "`Button S`", "a bare native name needing quotes going back");
  Check(Translate("`D-Pad Up` & Menu", To::Sdl) == "`Pad N` & Start", "native -> SDL, mixed quoting");

  // The round trip is exact, so switching back on the CONTROLS tab restores the profile.
  for (const auto& [sdl, deck] : kNames) {
    const std::string quoted = "`" + std::string(sdl) + "`";
    Check(Translate(Translate(quoted), To::Sdl) == quoted, "round trip");
  }

  // What must NOT be renamed.
  Check(Translate("`SDL/1/Xbox One S Controller:Button S`") ==
            "`SDL/1/Xbox One S Controller:Button S`",
        "a name qualified with another device");
  Check(Translate("toggle(`Button S`)") == "toggle(`A`)", "a function call keeps its name");
  Check(Translate("$Start + 'Start' /* Start */") == "$Start + 'Start' /* Start */",
        "variables, literals, comments");
  Check(Translate("0.5 * `Left Y+`") == "0.5 * `Left Stick Y+`", "a number");
  Check(Translate("`Unknown` | L1_x") == "`Unknown` | L1_x", "unmapped bare word untouched");

  // The startup repair's test: a profile in native names is left alone.
  Check(HasSdlNames("`Button S`") && HasSdlNames("Start"), "SDL names found");
  Check(!HasSdlNames("`A`") && !HasSdlNames("Menu") && !HasSdlNames(""), "native names are not");

  // Only SDL <-> SteamDeck is a rename.
  Check(Direction("SDL/0/Steam Virtual Gamepad", "SteamDeck/0/Steam Deck") == To::Deck, "to the Deck");
  Check(Direction("SteamDeck/0/Steam Deck", "SDL/0/Steam Deck Controller") == To::Sdl, "back to SDL");
  Check(Direction("SteamDeck/0/Steam Deck", "SDL/1/Xbox One S Controller") == To::Sdl,
        "SDL names are SDL's, any gamepad");
  Check(!Direction("XInput2/0/Virtual core pointer", "SteamDeck/0/Steam Deck") &&
            !Direction("SDL/0/Steam Deck Controller", "SDL/1/Xbox One S Controller"),
        "keyboard and SDL <-> SDL are not renamed");

  if (g_failures != 0)
    return EXIT_FAILURE;
  std::puts("deck_native_pad: all checks passed");
  return EXIT_SUCCESS;
}
