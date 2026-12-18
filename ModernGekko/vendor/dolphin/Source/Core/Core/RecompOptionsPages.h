// Copyright 2026 RingOut contributors
// SPDX-License-Identifier: GPL-2.0-or-later

#pragma once

// A settings page in the game's own format, built on the host and copied into guest RAM.
//
// The game draws a settings page from a list of 0x20-byte elements: one 0x0C element per
// row (pointing at a 0x58-byte row record), an EXIT item, and a 0x0F end. A row record names
// its label, its last value index, a value-name table (+0x1C), a value-index table (+0x20),
// the guest word holding the current index, flags, help message ids and an on-change callback.
// Rows here copy every other word from a template row the disc ships (Screen Ratio's), so the
// game draws them the way it draws its own. Notes: docs/superpowers/notes/2026-12-13-options-menu-us.md.
//
// No Dolphin dependencies: the bytes are built here and written by the caller.

#include <array>
#include <cstdint>
#include <string>
#include <utility>
#include <vector>

#include "RecompOptionsMenuUS.h"

namespace RecompOptionsPages
{
struct RowSpec
{
  std::string label;
  std::vector<std::string> values;
  std::string help;
  int current = 0;
};

// The 22 words of a row record as the disc ships it.
using RowTemplate = std::array<std::uint32_t, RecompOptionsMenuUS::kRowStride / 4>;

struct GuestImage
{
  std::uint32_t base = 0;
  std::vector<std::uint8_t> bytes;
  std::uint32_t page_addr = 0;  // the element list: what the screen's element pointer gets
  std::uint32_t rows_addr = 0;  // row record 0; record i is kRowStride further on
  std::vector<std::uint32_t> storage_addrs;  // row i's live value: its record's word +0x08
  std::uint32_t bank_addr = 0;  // the page's message bank (kPageBank), for the language slot
  std::uint32_t title_id = 0;   // the screen's title while the page is open
};

constexpr std::uint32_t MessageId(std::uint32_t bank, std::uint32_t index)
{
  return (bank << 24) | index;
}

// Shortens a value name to max_chars: at the last space that fits, else a hard cut; never
// leaves a trailing space.
inline std::string FitValue(const std::string& value, std::size_t max_chars)
{
  if (value.size() <= max_chars)
    return value;
  std::string out = value.substr(0, max_chars);
  const std::size_t space = out.rfind(' ');
  if (space != std::string::npos && space > 0)
    out.resize(space);
  while (!out.empty() && out.back() == ' ')
    out.pop_back();
  return out;
}

namespace Detail
{
class Writer
{
public:
  explicit Writer(std::uint32_t base) : m_base(base) {}
  std::uint32_t Here() const { return m_base + static_cast<std::uint32_t>(m_bytes.size()); }
  std::uint32_t Reserve(std::size_t n)
  {
    const std::uint32_t at = Here();
    m_bytes.resize(m_bytes.size() + n, 0);
    return at;
  }
  void Put32(std::uint32_t addr, std::uint32_t v)
  {
    const std::size_t o = addr - m_base;
    m_bytes[o] = static_cast<std::uint8_t>(v >> 24);
    m_bytes[o + 1] = static_cast<std::uint8_t>(v >> 16);
    m_bytes[o + 2] = static_cast<std::uint8_t>(v >> 8);
    m_bytes[o + 3] = static_cast<std::uint8_t>(v);
  }
  std::uint32_t String(const std::string& s)
  {
    const std::uint32_t at = Reserve((s.size() + 1 + 3) & ~std::size_t{3});
    for (std::size_t i = 0; i < s.size(); ++i)
      m_bytes[at - m_base + i] = static_cast<std::uint8_t>(s[i]);
    return at;
  }
  void PutLE32(std::uint32_t addr, std::uint32_t v)
  {
    const std::size_t o = addr - m_base;
    for (int b = 0; b < 4; ++b)
      m_bytes[o + b] = static_cast<std::uint8_t>(v >> (8 * b));
  }
  // A message bank file (see RecompOptionsMenuUS.h): text k is id index k + 1.
  std::uint32_t Bank(const std::vector<std::string>& texts)
  {
    const auto count = static_cast<std::uint32_t>(texts.size());
    const std::uint32_t file = Reserve(8 + 4 * count);
    PutLE32(file + 4, count);
    const std::uint32_t strings = Here();
    for (std::uint32_t k = 0; k < count; ++k)
      PutLE32(file + 8 + 4 * k, String(texts[k]) - strings);
    return file;
  }
  std::vector<std::uint8_t> Take() { return std::move(m_bytes); }

private:
  std::uint32_t m_base;
  std::vector<std::uint8_t> m_bytes;
};
}  // namespace Detail

// A message bank file at `base`, as bytes.
inline std::vector<std::uint8_t> BuildBank(const std::vector<std::string>& texts, std::uint32_t base)
{
  Detail::Writer w(base);
  w.Bank(texts);
  return w.Take();
}

inline GuestImage BuildPage(const std::vector<RowSpec>& rows, std::uint32_t base,
                            const RowTemplate& row_template, const std::string& title = "",
                            const std::vector<std::string>& leading = {})
{
  namespace US = RecompOptionsMenuUS;
  Detail::Writer w(base);
  GuestImage img;
  img.base = base;
  const auto n = static_cast<std::uint32_t>(rows.size());

  img.page_addr = w.Reserve((n + 2) * US::kElementStride);
  img.rows_addr = w.Reserve(n * US::kRowStride);
  const std::uint32_t storage = w.Reserve(n * 4);

  // The page's message bank: `leading` (texts whose ids must stay valid while it is installed),
  // the title, then per row its help and its values' full names.
  std::vector<std::string> texts = leading;
  texts.push_back(title);
  std::vector<std::uint32_t> help_ids, line2_ids;
  for (const RowSpec& row : rows)
  {
    texts.push_back(row.help);
    help_ids.push_back(MessageId(US::kPageBank, static_cast<std::uint32_t>(texts.size())));
    line2_ids.push_back(MessageId(US::kPageBank, static_cast<std::uint32_t>(texts.size() + 1)));
    texts.insert(texts.end(), row.values.begin(), row.values.end());
  }
  img.bank_addr = w.Bank(texts);
  img.title_id = MessageId(US::kPageBank, static_cast<std::uint32_t>(leading.size() + 1));

  for (std::uint32_t i = 0; i < n; ++i)
  {
    const RowSpec& row = rows[i];
    const auto count = static_cast<std::uint32_t>(row.values.size());
    const std::uint32_t index_table = w.Reserve((count + 1) * 4);
    const std::uint32_t name_table = w.Reserve(count * 4);
    for (std::uint32_t v = 0; v < count; ++v)
    {
      w.Put32(index_table + 4 * v, v);
      w.Put32(name_table + 4 * v, w.String(FitValue(row.values[v], US::kRowValueMaxChars)));
    }
    w.Put32(index_table + 4 * count, 0xFFFFFFFFu);

    const std::uint32_t record = img.rows_addr + i * US::kRowStride;
    for (std::uint32_t k = 0; k < row_template.size(); ++k)
      w.Put32(record + 4 * k, row_template[k]);
    w.Put32(record + 0x00, w.String(row.label));
    w.Put32(record + 0x04, count == 0 ? 0 : count - 1);
    // Words 2..6: the value the page shows and edits is word 2 (measured; the game fills it
    // from storage when it builds a page, which is before our rows are swapped in), the
    // rest the game's per-mode defaults. All start at the current value.
    for (std::uint32_t k = 2; k <= 6; ++k)
      w.Put32(record + 4 * k, static_cast<std::uint32_t>(row.current));
    // The drawer (fn_80134594's 0x0C case) takes the label and values from message ids
    // unless +0x50/+0x54 are 0 (then: word 0, and the string table at +0x1C); ours are
    // strings. The help bar always reads ids: line 1 +0x44, line 2 +0x48 plus the value index.
    w.Put32(record + 0x1C, name_table);
    w.Put32(record + 0x20, index_table);
    w.Put32(record + 0x44, help_ids[i]);
    w.Put32(record + 0x48, line2_ids[i]);
    w.Put32(record + 0x50, 0);
    w.Put32(record + 0x54, 0);
    w.Put32(record + 0x24, storage + 4 * i);
    w.Put32(record + 0x30, 0);  // no on-change callback: values apply when the page closes

    w.Put32(storage + 4 * i, static_cast<std::uint32_t>(row.current));
    img.storage_addrs.push_back(record + 0x08);

    const std::uint32_t element = img.page_addr + i * US::kElementStride;
    w.Put32(element, US::kElementRow);
    w.Put32(element + 4, record);
    w.Put32(element + 12, 1);
  }

  const std::uint32_t exit = img.page_addr + n * US::kElementStride;
  w.Put32(exit, US::kElementItem);
  w.Put32(exit + 4, US::kExitItem);
  w.Put32(exit + 8, 0x0100004A);
  w.Put32(exit + 12, 1);
  w.Put32(exit + US::kElementStride, US::kElementEnd);

  img.bytes = w.Take();
  return img;
}
}  // namespace RecompOptionsPages
