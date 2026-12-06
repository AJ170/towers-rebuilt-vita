# What comes from others

## The Two Towers: Definitive Mod (The128ReBits)

https://github.com/The128ReBits - the Extra Heroes mod: the idea of the extra heroes (another character on the hero's moves, a hero of his own with
his own records in the fourth hero's place: `src/game/world/heroes.c` follows what the mod does, in the port's own code) and the tables saying which of
Aragorn's bones each of theirs follows (`src/platform/guest_maps.inc`), taken from the copy in Gumpolas' TooTawersRecomp 2.0.3
(https://github.com/Gumpolas/TooTawersRecomp). How a guest is drawn here (`guest_gl.c`) is the port's own.

## The translations (Gumpolas' TooTawersRecomp, with The128ReBits' language tools)

https://github.com/Gumpolas/TooTawersRecomp, twotowers/lang: the texts of 38 languages and, for each, the pictures of the letters the game's fonts
lack (glyphs.bin; the port reads that format, src/platform/hud_gl.c). Not in this repository:
`tools/lang_files.py` makes the data folder's `lang/` (index.txt, `<code>.txt`, `<code>.glyphs`) out of a copy of theirs. MIT License, "Copyright (c) 2026 The Two Towers Recompiled
contributors", the same terms as below.

MIT License

Copyright (c) 2026 The128ReBits

Permission is hereby granted, free of charge, to any person obtaining a copy
of this software and associated documentation files (the "Software"), to deal
in the Software without restriction, including without limitation the rights
to use, copy, modify, merge, publish, distribute, sublicense, and/or sell
copies of the Software, and to permit persons to whom the Software is
furnished to do so, subject to the following conditions:

The above copyright notice and this permission notice shall be included in all
copies or substantial portions of the Software.

THE SOFTWARE IS PROVIDED "AS IS", WITHOUT WARRANTY OF ANY KIND, EXPRESS OR
IMPLIED, INCLUDING BUT NOT LIMITED TO THE WARRANTIES OF MERCHANTABILITY,
FITNESS FOR A PARTICULAR PURPOSE AND NONINFRINGEMENT. IN NO EVENT SHALL THE
AUTHORS OR COPYRIGHT HOLDERS BE LIABLE FOR ANY CLAIM, DAMAGES OR OTHER
LIABILITY, WHETHER IN AN ACTION OF CONTRACT, TORT OR OTHERWISE, ARISING FROM,
OUT OF OR IN CONNECTION WITH THE SOFTWARE OR THE USE OR OTHER DEALINGS IN THE
SOFTWARE.
