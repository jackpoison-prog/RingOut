// Copyright 2026 RingOut contributors
// SPDX-License-Identifier: GPL-2.0-or-later

#pragma once

// The Steam Deck's own controls, read directly (RingOut#26).
//
// Launched through Steam, the Deck's pad reaches SDL only as "Steam Virtual
// Gamepad", and that device can read centred and unpressed however it is bound
// (measured on the Deck 2026-09-01 and reported again in 2.0: launched from its
// folder the game worked, launched from Steam it saw no input in either mode, with
// Steam Input on or off). Dolphin also has a backend that reads the Deck's
// built-in controls straight from the hardware, "SteamDeck/0/Steam Deck", and it
// is listed in every launch context. So on a Deck a pad bound to the Deck's own
// controller is moved onto that device, with its bindings renamed from the SDL
// names the default profile uses to that backend's names.
//
// No Dolphin headers: unit-tested on its own (tests/deck_native_pad_test.cpp).

#include <algorithm>
#include <array>
#include <optional>
#include <string>
#include <string_view>
#include <utility>

namespace RingOutDeckPad
{
// SDL gamepad name -> SteamDeck backend name (Dolphin's SDLGamepad.h and
// SteamDeck.cpp). Stick Y: both read + for up -- Dolphin's SDL backend inverts
// SDL's axis, and the Deck's report is + for up (SDL negates it).
inline constexpr std::array<std::pair<std::string_view, std::string_view>, 26> kNames = {{
    {"Button S", "A"},
    {"Button E", "B"},
    {"Button W", "X"},
    {"Button N", "Y"},
    {"Shoulder L", "L1"},
    {"Shoulder R", "R1"},
    {"Trigger L", "L2"},
    {"Trigger R", "R2"},
    {"Start", "Menu"},
    {"Back", "View"},
    {"Guide", "Steam"},
    {"Thumb L", "L3"},
    {"Thumb R", "R3"},
    {"Pad N", "D-Pad Up"},
    {"Pad S", "D-Pad Down"},
    {"Pad W", "D-Pad Left"},
    {"Pad E", "D-Pad Right"},
    {"Left X-", "Left Stick X-"},
    {"Left X+", "Left Stick X+"},
    {"Left Y-", "Left Stick Y-"},
    {"Left Y+", "Left Stick Y+"},
    {"Right X-", "Right Stick X-"},
    {"Right X+", "Right Stick X+"},
    {"Right Y-", "Right Stick Y-"},
    {"Right Y+", "Right Stick Y+"},
    {"Misc 1", "Quick Access"},
}};

// Whether a device string ("SOURCE/ID/NAME") is the Deck's own pad as SDL sees
// it, in or out of Steam.
inline bool IsDeckSdlPad(std::string_view device)
{
  if (!device.starts_with("SDL/"))
    return false;
  return device.ends_with("/Steam Deck Controller") || device.ends_with("/Steam Virtual Gamepad");
}

inline bool IsDeckNative(std::string_view device)
{
  return device.starts_with("SteamDeck/");
}

// Which way a profile's names have to go when its pad moves from one device to
// another. Only the two backends that name the Deck's own pad are paired: SDL
// names every recognised gamepad the same way, so SDL <-> SteamDeck is a pure
// rename, while any other pair (a keyboard, say) has no meaningful mapping.
enum class To
{
  Deck,
  Sdl,
};

inline std::optional<To> Direction(std::string_view from_device, std::string_view to_device)
{
  if (from_device.starts_with("SDL/") && IsDeckNative(to_device))
    return To::Deck;
  if (IsDeckNative(from_device) && to_device.starts_with("SDL/"))
    return To::Sdl;
  return std::nullopt;
}

inline std::string_view Rename(std::string_view name, To to)
{
  for (const auto& [sdl, deck] : kNames)
  {
    if (name == (to == To::Deck ? sdl : deck))
      return to == To::Deck ? deck : sdl;
  }
  return name;
}

namespace detail
{
inline bool IsAlpha(char c)
{
  return (c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z');
}

// The characters Dolphin's lexer takes into a bareword or a $variable.
inline bool IsWordChar(char c)
{
  return IsAlpha(c) || (c >= '0' && c <= '9') || c == '_';
}
}  // namespace detail

// A binding expression with every control name renamed (see Rename). Names can
// appear two ways, and both are handled: `quoted`, as the default profile writes
// them, and bare, which is how Dolphin's own mapping writes an all-letter name
// (`Start`, `A`, `Menu`) when a control is rebound on the CONTROLS tab. A quoted
// name qualified with another device (`DEV:name`), a function call, a $variable,
// a 'literal' and a /* comment */ are left as they are, and so is a name with no
// twin on the other backend (it binds to nothing, as it would have).
inline std::string Translate(std::string_view expr, To to = To::Deck)
{
  using detail::IsAlpha;
  using detail::IsWordChar;
  std::string out;
  out.reserve(expr.size() + 16);
  std::size_t i = 0;
  const auto copy_through = [&](std::size_t end) {
    const std::size_t stop = end == std::string_view::npos ? expr.size() : end;
    out += expr.substr(i, stop - i);
    i = stop;
  };
  while (i < expr.size())
  {
    const char c = expr[i];
    if (c == '`')
    {
      const std::size_t end = expr.find('`', i + 1);
      if (end == std::string_view::npos)
      {
        copy_through(end);
        break;
      }
      const std::string_view name = expr.substr(i + 1, end - i - 1);
      out += '`';
      out += name.find(':') == std::string_view::npos ? Rename(name, to) : name;
      out += '`';
      i = end + 1;
    }
    else if (c == '\'')
    {
      const std::size_t end = expr.find('\'', i + 1);
      copy_through(end == std::string_view::npos ? end : end + 1);
    }
    else if (c == '/' && i + 1 < expr.size() && expr[i + 1] == '*')
    {
      const std::size_t end = expr.find("*/", i + 2);
      copy_through(end == std::string_view::npos ? end : end + 2);
    }
    else if (c == '$' || IsAlpha(c) || (c >= '0' && c <= '9'))
    {
      std::size_t end = i + 1;
      while (end < expr.size() && (IsWordChar(expr[end]) || (c != '$' && !IsAlpha(c) && expr[end] == '.')))
        ++end;
      const std::string_view word = expr.substr(i, end - i);
      std::size_t next = end;
      while (next < expr.size() && (expr[next] == ' ' || expr[next] == '\t'))
        ++next;
      const bool is_call = next < expr.size() && expr[next] == '(';
      const std::string_view mapped = !IsAlpha(c) || is_call ? word : Rename(word, to);
      if (mapped == word)
      {
        out += word;
      }
      else
      {
        const bool bare = std::ranges::all_of(mapped, IsAlpha);
        if (!bare)
          out += '`';
        out += mapped;
        if (!bare)
          out += '`';
      }
      i = end;
    }
    else
    {
      out += c;
      ++i;
    }
  }
  return out;
}

// Whether an expression still names SDL controls -- a profile left that way on
// the SteamDeck device binds nothing (RingOut#26, second report: the CONTROLS
// tab used to switch the device without renaming, and saved it).
inline bool HasSdlNames(std::string_view expr)
{
  return Translate(expr, To::Deck) != expr;
}
}  // namespace RingOutDeckPad
