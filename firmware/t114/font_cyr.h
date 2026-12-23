#pragma once
#include <stddef.h>
#include <stdint.h>

// Text for the node's screen beyond ASCII (13 Dec 2026): UTF-8 decoding and the Cyrillic
// glyphs of font_cyr.cpp. Arduino-free; screen.cpp draws with it.
namespace reticulim {
// Next code point of zero-terminated UTF-8; returns the bytes used, 0 at the end. Broken
// sequences give '?'.
size_t utf8Next(const char* text, uint32_t& code);
size_t utf8Chars(const char* text); // code points (screen cells)

enum GlyphKind : uint8_t { GlyphClassic, GlyphOwn };
// How to draw code: GlyphClassic -> the GFX classic font's character ascii (printable
// ASCII, a Latin look-alike such as Cyrillic A U+0410 -> A, or '?' for anything unknown);
// GlyphOwn -> rows (8 rows of 5 bits, bit 4 = left column).
GlyphKind glyphFor(uint32_t code, char& ascii, uint8_t rows[8]);
size_t cyrillicGlyphCount();
}
