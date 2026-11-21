# Fonts

- **Dialogue and menus:** the game's own font (font_ascii in font_dds.cns): English uses its full-width Latin glyphs, spaced proportionally by the glue.
- **Redrawn menu graphics** (tools/redraw.py, text/gfx/*.tsv): rendered with Baskerville (macOS system font, `/System/Library/Fonts/Supplemental/Baskerville.ttc`). **Before a public release, swap it for an openly licensed serif** (e.g. EB Garamond or Libre Baskerville, SIL OFL) and keep the font file and its licence in the repo: redrawn images ship inside the patch.
