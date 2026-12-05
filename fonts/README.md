# Display fonts

The display code uses two generated bitmap-font headers in this directory:

| File | Symbol | Size | Used for |
| --- | --- | --- | --- |
| `font_body_14.h` | `__DaisyFX_Body_14p` | 14 pt | All body text, parameter labels, tuner status and frequency, and the note-value symbols (see below) |
| `font_display_72.h` | `__Cabin_72p` | 72 pt | Tuner note name |

The file names are fixed because `hardware.cpp` includes them. The symbol names inside come from the font's own name and size (TTFont2Bitmap names them `__<FontName>_<size>p`), so if you change fonts, update the two `cFont` lines in `hardware.cpp` to match the new symbols.

## Generating the headers

Use TTFont2Bitmap (or any generator that produces the same `DadGFX::GFXCFont` layout). Check the descriptor at the bottom of each generated header for the symbol name, and use it in `hardware.cpp`. The glyph range used by the existing headers is ASCII 32-126. The 72 pt header only needs the glyphs the tuner shows (check the tuner drawing code in `hardware.cpp` for exactly which characters), which saves a lot of flash.

## Music-notation glyphs in the body font

Delay subdivisions are shown as note values. `TempoEffect::kSubdivisionGlyphs` (`effects/tempoeffect.cpp`) builds each label from ordinary ASCII characters, so the body font must draw music symbols in those character slots instead of the usual punctuation:

| Character | Code | Symbol |
| --- | --- | --- |
| `\` | 92 | half note |
| `]` | 93 | quarter note |
| `^` | 94 | eighth note |
| `_` | 95 | sixteenth note |
| `` ` `` | 96 | augmentation dot |

The eight labels (1 to 8 sixteenths) are built from these characters: sixteenth, eighth, dotted eighth, quarter, quarter plus sixteenth, dotted quarter, double-dotted quarter and half note. Only the five characters above (codes 92 to 96) carry notation.

`font_body.ttf` is built by `build_body_font.py` (needs `pip install fonttools`): it takes `Liberation Sans/LiberationSans-Regular.ttf`, replaces those five glyphs with note and dot glyphs from `Bravura/BravuraText.otf` (SMuFL code points `U+E1D3`, `U+E1D5`, `U+E1D7`, `U+E1D9` and `U+E1E7`), scales and positions them for 14 pt text, and renames the result "DaisyFX Body" as the OFL requires of a modified version. Run `python build_body_font.py` from this directory; an optional argument changes the note scale (default 1.15). Then generate `font_body_14.h` from `font_body.ttf` with TTFont2Bitmap at 14 pt.

Licences: Liberation Sans 2.x (`Liberation Sans/LICENSE`) and Bravura (`Bravura/OFL.txt`, taken from the font's own metadata) are both SIL OFL 1.1, so the merged font stays under the OFL. Liberation Sans 1.x was GPLv2 with exceptions; do not use it.

The display font `font_display.ttf` is Cabin Bold, unmodified (`Cabin/OFL.txt`). `font_display_72.h` is generated from it at 72 pt for characters 35-71.

## Choosing fonts

Use fonts whose licence allows embedding and redistribution, and record each one in [../docs/third-party.md](../docs/third-party.md) with its licence text added to this directory. Suggested starting points (both SIL Open Font Licence):

- body: Liberation Sans (metric-compatible with Arial)
- display: Cabin Bold or ExtraBold (humanist sans in the spirit of Gill Sans)

Do not commit headers generated from commercial fonts such as Arial or Gill Sans.
