# Game data formats

What is inside the level / front-end bundles, the sound banks and the videos, which engine
function reads each kind of data, and the tools in `tools/formats/` that read and convert it.
All results come from the PS2 executable (`SLUS_205.78`, symbols) decompiled in Ghidra and
from the data on both discs; the Xbox side was matched by data layout. Outputs of the tools
go to `out/` (git-ignored: they are derived from the game).

| Tool | What it does |
|---|---|
| `tools/formats/bfutil.py` | bundle reader (asset table), bundle lists, PNG writer (shared) |
| `tools/formats/textures.py` | every texture of a bundle -> PNG (PS2 and Xbox) |
| `tools/formats/world.py` | Xbox level geometry -> glTF (vertex colours, light maps) and OBJ + MTL + PNG textures |
| `tools/formats/chars.py` | Xbox characters -> glTF (skeleton, skin, texture, all animations) + OBJ |
| `tools/formats/cloth.py` | level cloth (banners): game's spring simulation ported, OBJ rest / settled pose |
| `tools/formats/lensdrops.py` | the camera-lens water drops: reference implementation rendered over a picture |
| `tools/formats/rainfx.py` | rain splashes: reference implementation (spawning, VU1 droplet spray) |
| `tools/formats/vudis.py` | small PS2 VU microcode disassembler (reads MPG packets from the executable) |
| `tools/formats/props.py` | Xbox props -> OBJ + PNG, and every placed prop of a level (placed_props.obj) |
| `tools/formats/anims.py` | animation sets ("aniz", PS2 and Xbox): list, check, pose maths |
| `tools/formats/gltf.py` | glTF 2.0 writer used by chars.py |
| `tools/formats/objview.py` | quick software render of an OBJ to PNG, optionally textured (for checking) |
| `tools/formats/sound.py` | PS2 `.MSH/.MSB`, `.MIB` and Xbox `.xwb` -> WAV |
| `tools/formats/video.py` | videos -> MP4 (H.264 + AAC) for the Vita, using ffmpeg |
| `tools/formats/bff.py`, `luadump.py` | (earlier) bundle summary, Lua script dump |

Run them with `python -I tools/formats/<tool>.py --help`. Inputs can be files, folders or the
words `ps2`, `xbox`, `all` (the extracted discs under `disc/`).

## 1. Bundles (`.BF?`) and asset tags

Layout (`src/game/bundle.c`): `u32 9`, `u32 table offset T`, the assets, at `T`: `u32 count`
+ count x `{u32 tag, u32 offset, u32 name hash}`. Level bundles are per hero (`.BFA/.BFL/
.BFG/.BFI` = hero 1-4), `UI/*.BFF` = front end. The name hash is a 32-bit value (0 for
unnamed assets); the hash function used for database field names is
`h = h + c + (h << (c & 7))` over the characters (ClEnemyDB::load), the asset-name hash is
probably the same family but no names matched yet.

All tags are dispatched in **`CYoGameData::parseBFFEntries`** (PS2 0x10eff0) for level
bundles - first pass over all assets, then a second pass for tags 500 / 906 / 907 - and by
the front-end game modes for UI bundles. `_gGraphics` is the platform graphics object
(PS2 `CYoPS2Graphics`); "vt+0x20" = its virtual method at that offset. Every loaded asset
object goes into the CYoGameData per-kind list and the 2048-slot hash table (+0x2838) under
its name hash.

Counts: "levels" = the 60 PS2 / 56 Xbox level bundles (min-max per bundle, average size);
"UI" = number of front-end bundles that have the tag : total assets.

| tag | kind | levels PS2 / Xbox | UI | consumer (PS2) | structure |
|---:|---|---|---|---|---|
| 0 | **world** (level geometry) | 1 (6.7 MB) / 1 (5.5 MB) | - | `ClWorld::loadFromMemory` 0x2088d0 (+ ClSceneRegistration, ClFrontumList, ClRain, ClDecalManager init) | "PSWB" v0x17 / "XBWB" v0xc, offsets fixed up in place; section 3 |
| 100 | character mesh | 2-33 (1.1 MB) | - | vt+0x1c `loadObjectGeom` 0x106a70 (checks `CModelVersionString`) | PS2 "YO22" v2 / Xbox " XBG   7": section 3b |
| 150 | character animation set | 2-33 (2 MB) | - | vt+0x20 `loadObjectAnim` 0x106940 -> ClAnimBin | "aniz" v2, same layout on both platforms: skeleton + animations; section 3b |
| 200 | static prop mesh | 15-68 (0.7 MB) | - | vt+0x24 `loadStaticMesh` 0x1068d0 -> `ClStaticPropData::loadFromMemory` 0x203f70 | "prps" (PS2) / "prxb" (Xbox) version 3: section 3c |
| 300 | level texture | 14-69 (1.8 / 1.2 MB) | - | vt+0x38 `createTextureAsset` 0x106be0 | texture header + pixels; section 2 |
| 350 | UI / HUD texture | 3-40 | 22 : 682 | game-mode `enter` functions, `ClHud::initTextures`, `ClGameModeStartup` (looked up by name hash; counted as "UI text" in the loader) | texture; the 640x448 / 640x480 stills are here |
| 351, 352 | HUD / particle textures | - | 10 : 103 each | main menu / level select / buy screens, `ClHud::updateAuxHUDTexture`, `CActor::TriggerStruckParticle`, `ClProjectileObj` | texture |
| 400 | Lua script snapshot | 1 (0.77 MB) | - | `ClScriptVM::SetScriptData` | docs/lua-vm.md |
| 500 | object records | 106-1344 | - | `CYoGameData::loadObjectInstance` (2nd pass) | `{type, name length, name, data}`; docs/script-system.md |
| 700 | particle effects | 1 (0.46 / 0.37 MB) | 7 : 7 | `ClPfxMachine::initialize` 0x22bd80 | "arps" (PS2) / "arxb" (Xbox) v13: effects -> emitters -> functions + settings, embedded props and textures; section 3d |
| 750 | cinematic ("Bard") | 1-39 (0.18 MB) | - | vt+0x28 `loadObjectCinematic` 0x106a10 -> `ClBard::correctOffsets` | "brxb" v4, same on both: timed instruction list (camera, actors, props, particles, lights, screen); section 3f |
| 800 | font | 1 | 2 : 5 | `ClFont::initializeType` 0x1b6620 (name = font slot) | "PF" (PS2) / "XF" (Xbox) v1: glyph table + font texture; section 1b |
| 900, 901, 902 | string database | - | STARTUP / startup only | `ClStrDbase::loadDatabaseFileFromMemory` 0x1b5570 (name = database number; tag = language slot 0/1/2) | "OBSS" v1; section 1b |
| 905 | subtitle / voice-over | 1-9 | 1 : 8 | vt+0x2c `loadObjectSubtitle` 0x106990 -> ClSubtitleAsset slot 0 (name 0xf = not registered) | "OBST" v1: timed lines (float start/end); section 1b |
| 906, 907 | subtitle slots 1, 2 | 1-9 | 1 : 8 | 2nd pass: `ClSubtitleAsset::setSubtitleData(asset, data, 1 / 2)` on the 905 object with the same name | "OBST" v1 |
| 910 | enemy database | 1 | - | `ClEnemyDB::load` 0x22c440 | "DBDB" v1 (below) |
| 920 | weapon database | 1 | - | `ClWeaponDB::load` | "DBDB" |
| 930 | linked-animation database | 1 | - | `ClLinkedAnimDB::load` | "DBDB" |
| 940 | blast database | 1 | - | `ClBlastDB::load` | "DBDB" |
| 950 | path map | 0-1 | - | `PathMapManager::BuildPathRooms` 0x14ac40 | rooms with walk grids, doors, room links, route waypoints; section 3e |
| 960 | pickup database | 1 | - | `ClPickupDB::load` | "DBDB" |
| 970 | projectile database | 1 | - | `ClProjectileDB::load` | "DBDB" |
| 980 | upgrade database | 1 | - | `ClUpgradeDB::load` | "DBDB" |
| 1050 | front-end character mesh | - | 5 : 20 | `ClFrontEndAssetMgr::addAsset` (group 0), used by main menu / level select / buy screens | as tag 100 |
| 1100 | front-end animation | - | 5 : 20 | ClFrontEndAssetMgr (group 0) | as tag 150 |
| 1150, 1151 | front-end textures (group 0) | - | 5 : 20 each | ClFrontEndAssetMgr | texture |
| 1200 | front-end prop (group 1) | - | 5 : 25 | ClFrontEndAssetMgr | as tag 200 |
| 1250 | front-end texture (group 1) | - | 5 : 25 | ClFrontEndAssetMgr | texture |
| 1300 | front-end prop (group 2) | - | 5 : 5 | ClFrontEndAssetMgr | as tag 200 |
| 1350 | front-end texture (group 2) | - | 5 : 5 | ClFrontEndAssetMgr | texture |
| 1400 (0x578) | decal texture | 4 | - | vt+0x38 `createTextureAsset` + `ClDecalManager::setDecalTexture(name, pbi)` (name = decal slot 0-3) | texture |
| 600, 1000 | (skipped by the loader) | - | - | - | not present on the discs |

"DBDB" databases (`ClEnemyDB::load`): `'DBDB'`, `u32 1`, ..., `+0xc u32 record count`,
`+0x10 u32 offset of the records`; each record = `u32 n`, then n x `{u32 field-name hash,
u32 value or string offset}`; the loader looks fields up by hashing their names.
`tools/formats/dbdb.py` dumps them as JSON: field names are recovered by hashing every
string in the two executables (all named except 8 of the 95 enemy fields - those 8 are
not read by `ClEnemyDB::load` at all: none of its 95 field-name strings hashes to them,
so they are leftovers of the editing tool; the loader's 8 names missing from the data
(ENEMY_DAMAGE_SOUND_CHANCE4 / 5, _PITCH4 / 5, ENEMY_TARGET_ALLIES, ENEMY_SIZE_VARIANCE,
ENEMY_FIRE_INTERVAL / _DURATION) keep their defaults), and each
field's type is decided over its records (text offset / small integer / float). One
database per platform, the same content on PS2 and Xbox: 910 enemies (104 records: heroes,
enemies and breakable props such as "Chest 16" - HP, armour, ranges, AI and targeting,
particles, sounds, damage-state thresholds), 920 weapons (41), 930 linked animations (130),
940 blasts (12), 960 pickups (1 record of amounts: HEALING_HEAL, ORC_DRAUGHT, CAKE ...),
970 projectiles (27: gravity, length, range, lifetime ...), 980 upgrades (51: name,
price, hit values). Checked against `ClEnemyDB::load` 0x22c440 (80 fields with their
record offsets, e.g. ENEMY_ID +0x20, ENEMY_MAX_HP +0x24, ENEMY_EXPLOSION_TYPE +0x120).

Platform-independent assets (same bytes layout on PS2 and Xbox): 150, 400 (different
layout, same content), 500, 750, 900-907, 910-980. Platform-specific: 0, 100, 200, 300,
350-352, 700, 800, 1050-1400 (graphics data).

## 1b. Text - `tools/formats/text.py`

- **Strings** ("OBSS", tags 900-902): `'OBSS', u32 1, u32 1, u32 count`, then `count x {u32
  string id, u32 offset}`; UTF-16LE, 0-terminated. Asset name = database: 0 = game and menu
  text (458 strings PS2 / 463 Xbox, in STARTUP.BFF), 1 = credits (1,212 / 1,320, in
  CREDITS.BFF). Tags 900 / 901 / 902 are the three language slots
  (`ClStrDbase::ClStrList::getStringByLevel` 0x1b5350, `ClConfiguration` language level);
  the USA discs carry English in all three.
- **Subtitles** ("OBST", tags 905-907 = the same three language slots; 287 per console):
  `'OBST', u32 1, u32 line count, u32 0`, then 16-byte lines `{u32 key, u32 text offset,
  float start s, float end s}` (line 0 empty); text UTF-16LE. The key is not a hash of the
  text (a key from the original subtitle source); the asset names in the front end are
  small numbers (10-27, the videos), in levels 32-bit hashes (not of the stream names).
- **Fonts** ("PF" PS2 / "XF" Xbox, tag 800; `ClFontType::initialize` 0x1b5a20,
  `getCharacterDescription` 0x1b5980, `ClFont::ClData::drawLine` 0x1b5c20): `u16 magic, u16
  1, u32 size, u16 range count, u16 line height, u32 range table offset, u32 texture offset`
  (an ordinary PS2 "pb" / Xbox "xb" texture inside the asset: PS2 256 x 220 grey, Xbox 256 x
  256 A8); ranges `{u32 count, u32 first character, u32 glyph table offset}`; glyphs 0x14
  bytes `{u32 u0, v0, u1, v1, u16 advance width, ...}`. A character is drawn as the
  textured box (u0, v0)-(u1, v1) at (x, y) - (x + advance, y + line height); x += advance.
  Checked by drawing text from the exported atlases on both platforms.
`text.py` writes the strings as JSON + text, the subtitles as JSON + SRT and each font as
PNG + JSON (glyph boxes, widths); run over both discs: 10,359 strings, 574 subtitle assets,
11 fonts, 0 errors.

## 2. Textures (`tools/formats/textures.py`)

Found in the texture tags above and inside the world asset (the world's own surface, sky,
cloud and water textures). The tool scans the world for valid headers.

**PS2 "ClPbi"** (`ClPbi::load` 0x170020, `ClPbi::initialize` 0x16fef0), 0x80-byte header:

| off | field |
|---|---|
| 0 | `'p' 'b'`, u16 version 4 |
| 4 | u32 data size (after the header) |
| 8 / 10 | u16 width / height |
| 0xc | u32 PixFmt: 0 CT32, 1 CT24, 2 CT16, 3/4/7/10 T8, 5/6/8 T4 (`PixFmt_to_SCE_GS_PSM_table` 0x35e400) |
| 0x1c | u8 mip count |
| 0x1d | u8 palette count (PixFmt 4: n x 256 RGBA32 palettes at +0x80, GS CSM1 order) |
| 0x20 | u32 mip offsets[7] (from the end of the palettes) |
| 0x58 | u32 upload PixFmt |
| 0x68 | u8 buffer width per mip (TBW) |

Pixels are linear, alpha 0x80 = opaque. **Exception:** most world textures are PixFmt 4 with
upload PixFmt 0: their 8-bit pixels were pre-arranged so that the game can upload them as a
32-bit image of half the size; the tool undoes this by emulating the GS memory (write as
PSMCT32, read back as PSMT8). PixFmt 3 (no palette of its own, 04BALIN1 / 21ORTH2) is
exported as grey levels. Seen: PixFmt 0, 1, 2, 3, 4.

**Xbox** (version 5), 0x80-byte header: `'x' 'b' u16 5`, `+4 u32 width`, `+8 u32 height`,
`+0xc u32 engine format`, `+0x30 u32 data offset` (from the header; for world textures from
the world's GPU data block), `+0x38` the D3D8/NV2A `Format` word (bits 8-15 = X_D3DFMT,
16-19 mip levels, 20-23 / 24-27 log2 width / height), `+0x40 u32 data size`. Formats seen:
DXT1 (most), DXT5 (0x0f, UI), A8R8G8B8 (swizzled), LIN_A8R8G8B8, A1R5G5B5, A8. Swizzled
formats use the NV2A Morton order.

Run over both discs: **162 bundles, 24,080 textures (4,367 distinct), 0 errors.** World
textures exist in the same sizes on both platforms (e.g. Weathertop 109 vs 110 world
textures, 275 of 275 compared level textures same size).

**Better source for the Vita: Xbox.** Same resolution, and DXT1/DXT5 are native texture
formats of the Vita GPU (UBC1/UBC3), so they can be used as they are (4 bits per pixel, no
conversion, mip chains included). The PS2 world textures are 8-bit palettised (also
usable on the Vita as P8, but they need the GS unswizzle and palette reorder). Note: PS2
world textures are stored upside down compared with the Xbox ones (opposite V convention).

## 3. World (tag 0) - `tools/formats/world.py` (Xbox)

Header (same field meanings on both platforms; Xbox fields after 0x38 are re-arranged):
`+0` magic, `+4` version, `+8` total size, `+0x10` sector count, `+0x14` portal count,
`+0x18` texture count, `+0x30` sector table (offsets), `+0x70..0x7c` node / terminal node
counts, `+0x80` light-map count, `+0x84` vertex count, `+0x88` triangle count, `+0x8c`
collision triangles, `+0x90..0x98` water patches / billboards / plants, `+0xd0..0xf8` sun
direction / colour, ambient colour (ClWorld::loadFromMemory prints these).
PS2: `+0x38` texture containers (16 bytes: `{?, pbi[3]}`), `+0x44` collision tree,
`+0x48` collision materials (0x54 bytes), `+0x4c` sky dome, `+0x50` fog, `+0x58` clouds.

- sector: `char name[16]`, bbox min/max, ..., `+0x40` root node.
- node (0x50 bytes): bbox min/max, `+0x20` child offsets[8], `+0x44` child count, `+0x48`
  draw data (leaves only), `+0x4c` collision node.
- **Xbox draw data**: `+0x20` vertex count, `+0x24` strip triangle count, `+0x28` batch
  count, `+0x30 'XBDD'`, `+0x34 n`, then n x 36-byte batches `{i32 texture (bit 31 = a
  flag), i32 light-map texture or -1, i32 texture, i32 -1, u32 render flags (0/3/4/7, below),
  u16 first vertex, u16 vertex count, u32 first index, u32 index count, u32 0}`.
  The GPU resource table (`+0x40`) lists the texture headers, then one D3D vertex buffer and
  one index buffer **per texture** (`{common, data offset, lock, ?, size}`), then the data
  block base. A batch draws an indexed triangle strip from its texture's buffers, indices
  relative to the buffer start (D3D MinIndex = first vertex). Vertex = 32 bytes: `float x,
  y, z`, `u32 colour (BGRA, pre-lit)`, `float u, v`, `float u2, v2` (light map).
  Checks: vertex sum = header vertex count and strip triangle sum = header triangle count
  on every level.
- **PS2 draw data** (`tools/formats/ps2world.py`, packet parser `ps2geom.py`): `u32 n`,
  ..., `+0x10` -> n x 12-byte entries `{u32 flags (0 / 8 / 9 / 0xc), u32 texture index,
  u32 DMA chain offset}` (`ClWorldDrawData::correctPointers` 0x172420). The chain (DMA
  tags 1 CNT, 5 CALL = shared GS set-up, 6 RET / 7 END) carries VIF code for VU1; the
  geometry is in UNPACK V3-32 blocks: first a GIF tag (NLOOP = vertex count, REGS = ST,
  RGBAQ, XYZF2), then per vertex `(x, y, z) (s, t, flags) (r, g, b)` - flags 0x8000 = GS
  ADC (no triangle: the first two vertices of each strip), colours 128 = 1.0. Triangle
  strips, each batch starts a new strip. Texture = PS2 header `+0x38` container
  `16 x index + 4` -> pbi header. Checks: vertex total = header `+0x84` on every level,
  triangles within 0.8 % of `+0x88` (zero-area joints dropped). **Same data as the Xbox
  world:** positions equal (99.7 % of Weathertop's vertices), texture numbers equal, PS2 t
  = -Xbox v, Xbox colour = 2 x PS2 colour.

Run: **all 56 Xbox level bundles, 0 errors** (e.g. Weathertop 21,692 vertices / 15,819
triangles / 38 textures; Fangorn 145,822 vertices). `objview.py` renders a preview:
`python -I tools/formats/objview.py out/world/01weat1_bfa/world.obj out/weat.png`.
**Lighting / light maps.** Each batch names a light-map texture or -1. Light maps are the
last textures of the level's list (small DXT1, mostly 8x16 / 16x8, some up to 128x128) and
cover only a few percent of the geometry (Weathertop 58 light maps on 2,755 of 21,692
vertices; Fangorn 2 and Orthanc 1 have none). Most lighting is baked into the vertex
colours. Light-mapped batches have white vertex colours and the light maps hold the same
range of values as vertex colours elsewhere, so the rule is
`colour = texture(uv) x (light map(uv2) if the batch has one, else vertex colour)`.
Plain multiply (x1) is confirmed by the PS2 data: the PS2 stores the same vertex colours on
the GS scale (128 = 1.0) and the Xbox values are exactly twice them (median ratio 1.98), so
Xbox colour / 255 is already the final brightness; light maps hold the same range, so they
are x1 too.

**Batch render flags** (Xbox batch loop 0x47840, which keeps the batch's flag word in its
runtime node and re-sends state when it changes): bit 0 = texture wraps in U, bit 1 = wraps
in V (a clear bit sets address mode 3 = clamp in the texture-stage shadow registers
0x124190 / 0x124194); bit 2 = no back-face culling (0x114f20 writes NV2A method 0x308 cull
enable = 0, else 1 plus 0x39c cull face). So 0 = clamped, 3 = tiled, 4 = clamped two-sided,
7 = tiled two-sided; the two-sided batches are the A1R5G5B5 cut-outs (leaves, fences).
Checks: flag-0 batches keep their UVs inside 0..1 (2,427 of 2,451 in five levels), flag-3
batches tile (6,684 of 6,738). The PS2 entries' own flags mean something else
(`ClWorldDrawData::draw` 0x176370 / `ClassifyNodeType` 0x1766e0): 1 = light map (draw
list 2, two textures), 2 / 0x10 / 0x20 / 0x40 = other draw lists (unused in the levels
except 0x20), 4 = a per-batch switch, 8 = lit by up to 3 nearest dynamic lights (torches;
only without a light map). `world.gltf` follows the Xbox flags: sampler wrap / clamp per
axis, `doubleSided` only for bit 2 (the triangle winding is right: 96 % of the downward
faces of Weathertop have geometry above them, i.e. they are undersides).

Output: `world.gltf` (+ `.bin`) - one primitive per (texture, light map) with COLOR_0,
TEXCOORD_0, TEXCOORD_1, unlit materials, texture as base colour and the light map as
occlusion texture on UV set 1 (and in `extras.lightmap`); viewers such as three.js then show
exactly the game rule. `world.obj` has the light maps sampled into the vertex colours.
Checked in three.js: light-mapped walls match their vertex-lit surroundings with the light
map on and stand out too bright with it off.
**Header pointers (both platforms):** `+0x34` portals, `+0x3c` markers (e.g. "CameraStart"),
`+0x44` collision tree, `+0x48` collision materials, `+0x4c` sky box texture list, `+0x50`
fog, `+0x58` clouds, `+0x60` cloth, `+0x64` specular settings; PS2 `+0x38` texture
containers, Xbox `+0x40` GPU resource table.

**Xbox collision tree** (`+0x44`; decoded by the collision session, src/game/world/collision.c):
nodes of 0x60 bytes `{float box min[4], box max[4], u32 children[8], u32 parent, u32 child
count, u32 triangle lists, then 0x14 bytes of run-time object lists}`; triangle lists `{u32 n,
u32 entries}`, entry `{u32 sector, u32 list}`, list `{u32 count, u32 triangles}`; triangle =
ClCollisionTriangle, 0x50 bytes `{v0, v1, v2 (w = 1 / edge normal length), n (w = 1 /
|n|), 16 bytes with the collision-flag byte at +0x4c}`. All offsets from the asset start. The
triangle sum equals header `+0x8c` (Rohan 1: 137 nodes, 3,622 triangles). The PS2 tree has the
same nodes with VU0 data blocks per sector instead.

**Water, plants, billboards** live in each leaf's draw data next to the batches: the
header's first four words are counts and the next four the list starts - list 1 = water
patches (+0x4 / +0x14), list 3 = plants (+0xc / +0x1c), list 2 = billboards (none in the
shipped levels). The sums equal the world header's counts (+0x90 water, +0x94 billboards,
+0x98 plants) on every level.
- water patch (Xbox, 0x74 bytes): `{u32 kind, u32 speed index, u32 alpha bytes, float UV
  scale, float rotation (degrees), u16 texture, u16 second texture / 0xffff, u32 colour
  (128 = 1.0), u32 ?, float bbox[4] (x0, y0, x1, y1), ..., +0x44 float origin[3], +0x54
  edge1[3], +0x64 edge2[3]}` = a parallelogram, drawn with scrolling UVs (`ClWorldWater`,
  PS2 0x2661e0); the water surface is not part of the level mesh. The PS2 record stores the
  same patch with an explicit fourth corner.
- plant (0xd0 bytes): `{u32 0, u32 kind (0, 3, 4, 7, 8), u32 texture, u32 0, 4 corners x
  {float pos[4], float uv[4], float rgba[4]}}` - a textured quad in strip order
  (`ClWorldPlant`, swaying by kind).

**Sky box** (`ClSkyDome`, PS2 0x245720): 6 textures (12 when header `+0xcc` > 0: the second
six are for reflections) on a 20000 x 20000 x 10000 box drawn around the camera - one
template square placed per face by the scale / offset / rotation tables at 0x35e160 /
0x35e1b0 / 0x35e110: face 0 = top, 1 = bottom, 2-5 = walls (512x256 images, horizon at
the bottom). The Xbox images are upside down compared with the PS2 ones (as for world
textures). Checked from inside the box in three.js: the horizon and clouds join at the
corners. Levels: 9 of 14 have all 6 faces, 3 have no bottom image, the indoor levels
(Balin's Tomb, Orthanc 1) have no sky.

Output: water and plants are part of `world.gltf` / `world.obj` (materials `tex<n>_water`,
`tex<n>_plant`, colour and transparency per vertex); the sky is `sky.obj` + PNGs (kept out
of the level file because of its size).

**Clouds** (header `+0x58`; `ClCloud`, PS2 initialize 0x284280 / draw 0x283ab0 / renderLayer
0x283df0): `u32 layer count`, then 0x20-byte layers `{float tile u, tile v, height, ?, size,
wind speed, wind direction (degrees), u32 texture}`. Each layer is a 17 x 17 grid over
[-far, far]^2 (far = the mission's far clip plane) whose height is far - distance from the
centre (alpha 0 where that is <= 0, so the edge fades), scaled by (size / far + 1)
sideways and (size + 50) / far upwards, lifted by the layer height, centred on the camera,
drawn alpha-blended without depth writes; the texture is tiled (tile u / v) and scrolled
along the wind direction at the wind speed. Weathertop: 2 layers (size 100 / 80, speed
0.004 / 0.015, tiles 2 / 3); only Weathertop (01WEAT1) and 17TOP1 have clouds. Far clip per mission
(`scaMissionClipPlaneMap` 0x36c160, 15 x {mission, near, far}, default 2 / 300): 800 for
mission 0 (00ISUL1), 400 for mission 8 (16ROHAN3), else 300. Mission numbers come from
`saMissionFileMap` 0x36c0e0: 0 00ISUL1, 1 01WEAT1, 2 02GATE2, 3 04BALIN1, 4 13AMON1,
5 14FANG2, 6 16ROHAN2, 7 16ROHAN1, 8 16ROHAN3, 9 17TOP1, 10 18HOLE1, 11 20YARD1,
12 21ORTH1, 13 21ORTH2, 14 20YARD1 (98NLC has none).

Output: the cloud layers are in `sky.obj` and `sky.gltf` (the glTF keeps the edge fade as
vertex alpha), camera at the origin.

**Water and cloud animation** (for the port; game time T advances by the frame time, at
most 0.1 s per frame - `ClWorldWater::beginDraw` 0x264710):
- water, kinds other than 2 (`SfFillWaterPacket` 0x2661e0): UV offset = frac(T x (-sin r,
  -cos r) x speed), r = the patch's rotation in degrees (sine exact at 0 / 90 / 180 / 270),
  speed = `sWaterSpeeds` 0x377e30 [speed index] = {0, 0.2, 0.4, 0.8, 1.6, 0.067, 0.033};
- water kind 2 ("procedural", e.g. all of Fangorn's river): no scrolling; UV = world x / 64,
  y / 64; on the PS2 the 8-bit texture's palette is animated with noise
  (`tickProceduralWater` 0x25fa80, `sProceduralSpeed` = 30). The Xbox instead runs a
  **GPU ripple simulation** (below);
- clouds (`ClCloud::renderLayer`): offset -= (sin d, cos d) x wind speed x dt each frame,
  d = wind direction in degrees, kept in (-1, 1), applied after the tiling.
The glTF files carry this per material in `extras`: `uvScroll` = [du/dt, dv/dt] (UV units
per second) and for water `water` = {kind, speed_index, rotation_deg}; water patches with
different motion get separate materials (`tex<n>_water<k>`). The viewer used for checking
scrolls textures by `uvScroll` (not watched live: the browser pane was hidden).

**Xbox procedural water** (kind 2; renderer 0x49c88 / 0x49fd0, simulation 0x4a570-0x4b250,
all on the GPU; `tools/formats/xbps.py` prints the pixel shaders, `xbvs.py` the vertex
shaders):
- state (created by 0x4b370): three 128 x 128 A8R8G8B8 render targets (surfaces 0x40d590 +
  0x18 x i, textures 0x40c220 + 0x14 x i, memory pointers 0x40e930..0x40e938). Maps 0 / 1
  ping-pong (index 0x40e940) and hold **velocity in red and height in blue** (0x80 = 0.5 =
  still); map 2 (surface 0x40d5c0, texture 0x40c248) is scratch. One texel = 0.5 world
  units: the maps tile every 64 units, the same UV = xy / 64 as on the PS2. Init 0x4b1b0:
  all maps 0x80808080, then four ripples at (0, 0), (32, 0), (0, 32), (32, 32), strength
  0.26.
- ripples (0x4a470(x, y, strength), queued at 0x40bc20, count 0x40e914): texel =
  frac(x / 64) x 128 (likewise y). Added by a character that stands in a water patch
  (0x500f0; again once it has moved more than 0.01 units), by a script command
  (0xb1cd0: x, y, strength) and by 0xbe408. 0x4a570 draws each as a quad of the drop
  texture 0x40bbec, side 16 x strength texels (0x1711f0; 4 texels = 2 units for 0.26), centred on the point, blended into
  the current height map and repeated at the tile edges (up to 4 quads) so it wraps.
  Drop texture (built once by 0x4b370): 16 x 16 A8R8G8B8, all 0, then for every texel with
  d^2 = (x - 8)^2 + (y - 8)^2 byte 2 += trunc((1 - d^2 / 64) x 25.6) if d^2 <= 64 and
  += trunc((1 - d^2 / 16) x 25.6) if d^2 <= 16: a wide cone of radius 8 with a sharp
  one of radius 4 on top, peak 51. Byte 2 is red: a drop pushes the **velocity**.
- every frame while any kind-2 patch is visible (0x4b250), three full-map passes (a 128 x
  128 quad; each vertex shader sets oT<n> = position x c4 (1/128) + an offset constant):
  1. 0x4ac00 -> scratch: vertex shader 0x2e, constants c0-c3 = 0x40f7d8 (computed by
     0x10b4e0 from the tuning values 0.85 / 0.65 at 0x18d74c / 0x18d750: a = -0.85 / 128,
     b = 0.85 / 127.35, c0 (a, a), c1 (a, b), c2 (b, a), c3 (b, b)); t0 = centre, t1-t3 =
     three diagonal neighbours at +-0.85 texel, all from the current map; pixel shader 0xa:
     scratch.b = 0.5 + 0.5 x [(h1 - h0) + (h2 - h0) + (h3 - h0) + 0.169 x (0.5 - h0)].
  2. 0x4ae00 -> the other map: vertex shader 0x2f (c0 = (b, b), the 4th diagonal; t2 =
     scratch); pixel shader 0xb: L = (h4 - h0) + (2 scratch.b - 1) = sum of the 4 diagonal
     neighbours - 4 h0 + 0.169 (0.5 - h0); v' = v + 0.102 L (red); h' = 0.98 x
     (h0 + 0.102 x (2 v' - 1)) (blue; constants 0x1a = 0.102, 0x7d x 2 = 0.98).
     Simulated with 8-bit targets (`tools/formats/ripple.py`, a plain-Python reference):
     still water settles within ~100 frames at a uniform level (height 149 / velocity 140
     of 255 instead of 128 - invisible, only differences reach the normal map); a drop
     makes rings that spread and break up into a faint lasting shimmer kept alive by the
     8-bit rounding; nothing grows without bound.
  3. 0x4afc0 -> scratch: vertex shader 0x30, c0-c3 = 0x18d758 = one texel left / right /
     down / up; pixel shader 0xc: **normal map** red = 0.5 + (h_left - h_right), green =
     0.5 + (h_down - h_up), blue = 1.
  Then the ping-pong index flips and 0x40e954 = 0x18d744 (1/33; meaning not read).
- drawing (0x49c88): kind 2 patches get stage 0 = the normal map (scratch, 0x40c248) and stage 2 = the
  patch texture with pixel shader 0xd: `dot_st` + `dpndnt_gb` texture modes, i.e. the
  normal map bends the water texture's lookup, times the vertex colour (rgb, alpha). Other
  water kinds use pixel shader 1 (texture x vertex colour). 0x49fd0 draws the patches again
  over a copy of the screen (shader 0xe) for the see-through distortion; 0x49640 / 0x49d60
  are further passes over the same patches (not decoded).
For the port: the three passes above (128 x 128, CPU or GPU) driving a normal map that
offsets the water texture's UVs reproduce it; the PS2 palette noise is the simpler fallback.

**Xbox vertex shaders** (`tools/formats/xbvs.py` disassembles all 67; created by 0xe2030
from declarations 0x1c2d30 (0x20 bytes each) and programs 0x1c2c20; selected with
0xe2000(n)). Program = `{u16 0x2078, u16 instruction count}` + 16-byte NV2A instructions
(field layout in the tool, the same one the xemu emulator uses); constants c<n> here =
SetVertexShaderConstant(96 + n) (0x116a40 one register, 0x116aa0 four; ECX = register).
Groups: 0-7 world / static (transform c0-c3, vertex colour passed unchanged - no x2, which
matches the x1 light-map finding; texture + light-map UV; fog variants); 8 four-texture;
9-11 position + UV (fog variants); 12-29 skinned characters (bone matrices through a0.x,
fog and specular variants); 33 point sprites; 36-38 pass-through (screen-space quads);
46-48 the water simulation above. By their inputs / outputs (not matched to their callers
one by one): 30-32 and 58-60 lit / specular, 39-41 plain transforms, 42-45 and 49-52
a0.x-indexed (instanced or skinned effects), 53-57 and 61-66 other effects.


**Cloth** - `tools/formats/cloth.py` (header `+0x24` count, `+0x60` records of 0x50 bytes,
same on PS2 and Xbox; only Fangorn 2 has cloth: two banners): `{u32 kind, u32 cells x,
u32 cells y, u32 texture, float u0, u1, v0, v1, float corner0[3], corner_x[3],
corner_xy[3], corner_y[3]}` -> a (cells + 1)^2 point sheet. The game simulates it as
masses and springs (`ClCloth`, PS2 0x28abe0 / 0x28bfb0 / 0x28c6f0 / 0x28ab30):
- pinned points: kind 0 = the 4 corners, kind 1 = the first column, kind 2 = the top row
  (the Fangorn banners);
- springs between neighbours, both diagonals and points two apart, rest length = stored
  distance, stiffness 3, damping 1 (tables 0x35e540-0x35e590, the same for every kind);
- each step (frame time, at most 1/30 s): force = gravity (0, 0, -0.2) (`__sinit_ClCloth`)
  + wind x 0.2 + springs; free points: position += velocity x dt, velocity += force / 0.3
  x dt, velocity x 0.98.
The tool ports this step and the wind (below) and writes `cloth_rest.obj` (as stored),
`cloth.obj` (after 10 s) and `cloth.gltf` (the whole run as an animation "wind", 10 frames
per second as morph targets). Check: stable over 40 s; with the strongest gusts the 8-unit
banners swing about 4 units; springs stretch up to 28 % at peak gusts (the game's springs
are soft). The factor 2 on some edge springs of kind 0 is kept but its use is not decoded
(no shipped cloth is kind 0).

**Wind** (`ClWind`, PS2 tick 0x289b20, initialize 0x28a590 at level start, ticked every
frame from `CYoGameData::Update` 0x11a0f0): state {phase a, phase b, gust factor (1),
strength m, base direction (1, 0, 0), wind vector}. Per frame (dt): a += 0.3 dt;
b += 0.2 dt x gust; m = sin b, negative values x 0.2; gust = 2 while m > 0.6, else 1;
direction = base direction turned about the vertical by sin(a) x 0.2 x (1 - m) radians,
normalised; wind vector = direction x m; a and b go back to 0 past 2 pi. So the wind rises
and falls over about 30 s, swaying +-11 degrees. The base direction is set each frame to
minus the camera's viewing direction (CYoGameData +0x24f4 / +0x2504 / +0x2514 = camera
+0x464 / +0x474 / +0x484, column 1 of the look-at matrix that `ClCamera::lookAt` 0x17a5a0
builds: normalised target - eye), so the wind always blows towards the camera; `cloth.py --wind-dir`
picks a fixed one. Users: cloth (x 0.2), `ClWind::getMagnitude` (strength x (1 - base
z)); while m > 0.6 in levels with rain the rain is switched on and lens drops run at
m x 60, fading by 20 per second afterwards.

**Rain and snow** (world header `+0x54`; PS2 `ClWorld::hasRain` 0x205a40 /
`getRainImpactHeight` 0x205930, `ClRain::initialize` 0x283620, setters 0x2835a0-0x283610,
`__sinit_ClRain` 0x37ed70, `ClLenseWater::setRate` 0x288880). Block: `{u32 nx, u32 ny, float
cells per unit, float top, float x0, float y0, float 0, u32 offset of nx x ny i16 heights
(x 1/12, index iy + ix x ny), u32 type (0 rain, 1 snow), u32 snow texture, u32 snowflake
texture}`. The heights are where falling drops stop (ground or roofs; within about 1-2
units of the level geometry's top in the rain levels). Levels: rain in 17TOP1, 18HOLE1,
20YARD1; snow in 02GATE2 (10-unit cells); none elsewhere.
- rain: up to 1536 drops, 1/(rate x 1666.7) s between drops (rate 1 by default), falling at
  30 units/s along (0.1, 0.1, -0.99), spawned within 60 units of the camera, alpha 0.15 at
  the top to 0.275 at the bottom (x 128 on the GS), grey 0.8; up to 128 splashes where drops
  hit the impact height; with strong wind gusts the rain is switched on and lens drops
  appear (lifetime 0.6 s).
- falling particles - rain drops, and in snow mode the visible snow (`spawnRainParticle`
  0x282e60; the same VU0 arithmetic as `spawnSnowflake` 0x282640, decoded from the
  disassembly): spawn S = centre + ((r1 - 0.5) R, (r2 - 0.5) R, -0.25) (`createSpawnLocation`
  0x280760; R = 60 rain / 45 snow; r = `SfRandf`), d = |S - camera|, then S.z = camera z + 2
  + d x tan(field of view / 2) (so particles start just above the top of the view); direction
  = (0, 0, -1), every 4th one the slanted (0.1, 0.1, -0.99), rain adds wind x wind strength
  (snow uses no wind), normalised; speed 30 rain / 20 snow; not spawned below the impact
  height h; lifetime = (S.z - h) / (speed x |dir z|), snow at most pi s. (Formula with a flag
  U for levels without an impact grid: height uses max(r3, U), speed x (1.5 - 0.5 U), wind
  x (2 - U), lifetime 0.5 s when U = 0.) Up to 1536 rain drops / 128 snow drops, one every
  0.0006 s / rate.
- snow (02GATE2; renderSnowEffect 0x280d50, drawSnowDrops 0x2807f0 + VU1 microcode 0x30b690,
  `python -I tools/formats/vudis.py SLUS_205.78 30b690 37`): the snow drops are moved with
  the camera every frame and drawn as sprites (about 0.3 units) with the level's snow
  texture at S + dir x speed x age + side x sin(age x speed), side = (0, 0, 1) x (3 x a
  camera's viewing direction, see Wind) - a sideways sway of about 3 units across the screen; alpha blended, no depth writes.
  `spawnSnowflake` keeps a second list (128, one every 0.01 s, speed 10, wind x 0.5 x
  strength) that the PS2 updates but never draws (the snowflake texture is unused there).
- `tools/formats/rainfx.py --particles` runs this for a weather level (rain drops or snow)
  and writes their positions at a few moments.
- landing height along the fall path (`ClWorld::getRainImpactHeightFromOriginDirectionVU`
  0x205500): a 2D grid walk (DDA) from the spawn point along the direction; in each cell the
  path's height where it leaves the cell is compared with the cell's stored height, and the
  first cell at or above it is the landing cell (its height is returned); a zero x / y
  direction is replaced by 1e-7; leaving the grid returns the start height (the particle
  then gets no lifetime and is not kept).
- splashes (`spawnSplash` 0x282b00, `drawSplashes` 0x280ec0 and the VU1 splash microcode at
  0x30b440, read with `tools/formats/vudis.py`): one new splash every 0.0005 s while fewer
  than 128 exist (so the pool stays full), each living 0.5 s; position = camera + random
  offset in a 60 x 60 square (`SfRandf`: seed 0x58CD5D1B, x = x * 0x19FB4787 + 0x37ED14FF,
  (x & 0x7FFFFFFF) / 2^31), height = the impact grid; a random 'phase' 0..0.5; droplets 8 /
  4 / 1 when the squared distance to the camera is < 200 / < 900 / more. The microcode
  draws each droplet as a 2 x 2 pixel sprite in the rain colour with alpha 48 - 96 x age
  (of 128) at splash + (0.7071 (b - a), -0.7071 (a + b), 1) x phase x age, a and b from the
  VU random generator seeded with the splash's x (RINIT) xor y (RXOR) - straight-line spray,
  at most about 0.7 units sideways and 0.25 up, no gravity. Reference implementation:
  `tools/formats/rainfx.py` (writes `rain_splashes.obj` with the droplets at a few moments;
  the VU random generator is the one the PCSX2 emulator implements: RINIT / RXOR keep the
  23 mantissa bits under exponent 0x3F800000, RNEXT shifts left by one and feeds in bit 4
  xor bit 22).
- scripts scale these with the Lua bindings SetRainDropAlphaFactor,
  SetRainDropVelocityFactor, SetRainSpawnRateFactor, SetRainSpawnRadiusFactor and
  SetSnowSpawnCenter.
Output (world.py): `rain.json` (type, grid, settings, textures), `rain_heights.png`
(the height grid as an image, north up) and `rain_impact.obj` (the same as a surface, in
world coordinates).

**Water drops on the camera lens** - `tools/formats/lensdrops.py` (PS2 `ClLenseWater`:
initialize 0x289440, draw 0x288520, renderAllDrops 0x2888b0, setRate 0x288880, __sinit
0x37ee90; switched by the Lua binding ToggleLenseWater; no data on the disc - all procedural):
- a 32 x 32 circle texture is made at start-up (alpha 1 inside radius 1);
- each frame the 640 x 448 screen is copied into a 128 x 128 picture, its alpha cleared,
  the live drops drawn into it as stretched circle sprites (alpha only), and the picture
  laid back over the screen with alpha blending and bilinear filtering - so each drop shows
  a blurred, low-resolution copy of what is behind it;
- spawning: one drop every lifetime / rate seconds (rate = wind strength x 60 during
  strong gusts, lifetime 0.6 s, from ClWind), at most 100 alive; position and size from the
  game's random sequence x = x * 0x19FB4787 + 0x37ED14FF (seed 0x12345678): x = (n1 mod
  640) x 0.2, y = (n2 mod 448) x 0.2857, size = (n3 & 15) + 8 pixels of the small picture;
- a drop at t = age / lifetime: alpha 1 - t^2; size int((0.5 + 0.5 t^2) x size); length
  stretched by 1 + t x 7 x (1 - camera forward z) (it runs down the lens when the camera
  looks level); a 1-pixel jitter every 1/65 s; removed after the lifetime.
The tool runs this over any picture (e.g. a video frame) and writes a few frames, as a
reference for the port. `scAspectRatio` (0x381680, read through gp in `renderAllDrops`
0x288bd8, never written) is the stored constant 1.4285714 = 640 / 448, the PS2 screen's
shape: drops are drawn that much wider so they look round on the 4:3 picture - a port uses
its own screen's width / height.

## 3b. Characters and animations - `tools/formats/chars.py`, `anims.py`

Each actor's object record (tag 500) names its parts by hash: `+0x44` model (tag 100),
`+0x48` animation set (tag 150), `+0x4c` / `+0x50` textures (tag 300) for model part 0 / 1.

**Xbox model** (" XBG   7"): `+8` size, `+0xc` vertex data offset, `+0x2c` part count,
`+0x30` part records `{u32 vertex count, u32 0, u32 (runtime), 3 x u32 0, u32 index count,
u32 index offset (from that field), u32 palette size n, n x {u8 bone, u8 slot}}` (4-byte
aligned). Vertices of all parts follow each other, 48 bytes: `float pos[3], normal[3],
uv[2], register0, weight0, register1, weight1` (register = 3 x palette slot, the bone
matrix's vertex-shader constant). Each part is one u16 triangle strip. The front of the file
holds a shadow-volume mesh (positions + bone, triangles, edges).

**PS2 model** ("YO22" v2, `tools/formats/ps2chars.py`; used in place - `loadObjectGeom`
0x106a70 only checks the magic): `+8 u16` mesh size and `+0x10 u16` mesh start (quadwords),
`+0x12 u16` start of a second, untextured mesh (UNPACK V4-16 x, y, z, bone: the
shadow-volume mesh), `+0x18` 4 x `{u16 count, u16 quadword offset}` (shadow-volume
tables), `+0x2c float3` modulation colour, `+0x40 float3` origin, `+0x50 float3` scale.
`ClNoamPs2UcodeInterface::render` 0x285e10 sends the mesh as one DMA REF packet: STCYCL,
BASE, OFFSET, ITOP, then per batch an UNPACK V4-32 GIF tag (NLOOP vertices, REGS ST,
RGBAQ, XYZF2), an UNPACK V3-16 (signed) of 4 vectors per vertex and MSCNT:
`(qx, qy, qz)` position = origin + q x scale; `(w, 4 x bone0, 4 x bone1)` weight of bone0
(4096 = 1.0), bone1 gets the rest (-1 = one bone); `(s, t, adc)` UV x 4096, 0x8000 = no
triangle; `(nx, ny, nz)` normal (not unit length). Bones are skeleton indices (no palette).
The GS keeps its vertex queue across GIF tags, so **the strip runs on from one batch into
the next** (only ADC vertices restart it). One texture for the whole model (object `+0x4c`;
PS2 figures draw diffuse + optional specular, `RenderDiffuseAndSpecular` 0x1a2680).
Check against the Xbox models (96 models in both versions): positions, UVs, bones and
weights equal (median 100 % of vertices), triangle counts equal (median exactly, at worst
1.3 % fewer), faces point along the normals (99.5 %). Two models differ between the
versions (04BALIN1 0x48dcc884, 18HOLE1 0xa66a916a: other vertex counts).

**Animation set** ("aniz" v2, PS2 `ClAnimBin`, same layout on PS2 and Xbox):
- header: `+6 u16` animation slot count, `+8` skeleton offset, `+0x10` animation table
  (u32 offset per slot, 0 = none; e.g. Aragorn 207 slots, 67 used).
- skeleton "hier": `+8` bone count (51 Aragorn, 58 Frodo), `+0xc` bone records (0x80
  bytes: inverse bind matrix, bind matrix; row-major, row vectors), `+0x10` parent list
  (byte = parent + 1, 0 = root), `+0x14` "skel" extra data (bounding boxes, attachments).
- animation "anim" v3: `+8` end time in ticks, `+0x10 u16` ticks per second (300),
  `+0x20` per-bone header table. Bone header `{u8 rotation keys, u8 translation keys, u16}`
  then 8-byte rotation keys `{u16 time | sign of x, y, z and w << 15, i16 x, y, z / 32768}` (w rebuilt)
  and 8-byte translation keys `{u16 time, i16 x, y, z / 128}`; 0 keys = no change, 1 =
  constant, else lerp / normalised quaternion lerp (`SampleQuaternionStream` 0x1a0d70,
  `SampleTranslationStream` 0x19f2b0).
- The keys are changes relative to the bind pose: with row vectors,
  `skin(bone) = InvBind * (R(q) + t) * Bind * skin(parent)` (from the matrices that
  `ClNoamFigurePs2::ComputeSkeletalHierarchy` 0x19e1b0 feeds the VU0 microcode).
  Checked by posing the meshes (no tearing at any joint) and by loading the glTF files in
  three.js (textured, all clips play).

glTF export: one node per bone (rest transform `Bind * InvBind(parent)`), the skeleton's
own inverse bind matrices, every animation slot as a clip named `anim<slot>` (the game's
state machines refer to animations by slot number), and a root node turning the game's
Z-up into glTF's Y-up. Not exported yet: lip-sync / head-tracking extras, trigger data
(sounds, footsteps), weapons attached to bones (separate props).

## 3c. Props - `tools/formats/props.py`

**Xbox prop** ("prxb" v3): `+8` size, `+0xc` part count (0-29), `+0x10` part record
offsets, `+0x90` the prop's box (8 corners), `+0x11c` offset of the GPU data block.
Part record (0xec bytes): `+0` the part's matrix (3 x 3 rows + translation, row vectors -
used only when the prop is a destroyed model, see below), box, `+0xb4` vertex count, `+0xb8` index count,
`+0xc0` vertex offset in the data block, `+0xcc` vertex bytes, `+0xd4` index offset
(right after the vertices), `+0xe0` index bytes. Vertex = 32 bytes `float pos[3],
normal[3], uv[2]`; one u16 triangle strip per part.

**PS2 prop** ("prps" v3, `tools/formats/ps2props.py`; `ClStaticPropData::loadFromMemory`
0x203f70): `+0xc` part count, part records (0x94 bytes) from `+0x100`, then from `+0x100` +
(count x 0x94 rounded up to 0x80) one DMA chain per part (ending in a RET tag) with UNPACK
V3-32 GIF blocks as in the world, but per vertex `(x, y, z) (nx, ny, nz) (s, t, flags)` (no
colour: props are lit at run time). As for characters the strip carries on across the
batches of a part. Check against the Xbox props (197 in both versions): 51 of 52 Rohan 1
props have the same positions (the other is empty on both), triangle counts equal for
192 of 197 (the rest within 1.3 %), faces along the normals 99.7 %. The part records
(0x94 bytes) start with the same part matrix as on the Xbox; `ps2props.py` also writes
`placed_props_destroyed.obj` / `placed_props_damaged.obj` (Rohan 1: all 19 destroyed models
fill the same boxes as the Xbox ones).

**Where props are and which texture they use** come from the object records
(`CYoGameData::loadObjectInstance` PS2 0x119ab0 picks the class by record type):
- types 7 "propObj" (scenery) and 22 "weaponObj" (weapons lying in the level) both go to
  `CreateProp` 0x115640 (ClProp): `+0x28 float position[3]`, `+0x34 float rotation[3]`
  (radians; mostly only Z), `+0x40` prop hash, `+0x44` the **destroyed model** of a
  breakable (ClProp +0x584 -> +0x5c4, `ClProp::Init` 0x227440): its parts are the debris
  pieces, each starting at its part matrix (`getSubObjectMatrix`) before
  `setupDestroyedStaticProp` 0x2252f0 sends them flying, with an optional particle burst
  (ClProp +0x5c8); `+0x48 / +0x4c` model and animation set of props with moving parts
  (ClNoamController); `+0x50` texture hash; `+0x5c / +0x60 / +0x64` up to three
  damage-stage models (ClProp +0x578-0x580; Balin's Tomb, Helm's Deep).
- **How breakables break** (PS2 code): a breakable has an enemy-database record (ClProp
  +0x2f4); `ClProp::checkForBreakage` 0x226340 compares its health with the record's
  thresholds (ENEMY_DAMAGED_HP / DAMAGEDMESH2_HP / DAMAGEDMESH3_HP at +0x30..+0x38 -> damage-
  stage model 0-2; DAMAGEDTEXTURE1-4_HP at +0x3c..+0x48 -> damaged texture 0-3) and plays the
  record's particle / sound for the new stage (+0x50..+0x5c / +0x64..+0x70); at the last
  stage (or `SetDamageState(1)`, scripts) it calls `setupDestroyedStaticProp`.
  `ClGameObj::Die` 0x280220 fires the record's blast (ENEMY_EXPLOSION_TYPE +0x120, a
  blast-database id) at the object, plus ENEMY_DESTROY_PARTICLE_ID (+0x124) and
  ENEMY_DESTROY_SOUND_ID (+0x130).
- **Debris flight**: each piece of the destroyed model gets a `ClTetraBody` (0x246420-
  0x247d80; pool `ClBodyManager`, 0x26f0a0-0x26f6c0) living ClProp +0x5d8 = 4 s: four points
  of a regular tetrahedron (edge 2), put at the piece's pose (turned 90 degrees about X).
  Per frame: velocity += blast push; position += velocity x dt; the lowest point's move is
  tested against the level (`isPointCollisionAll`) - on a hit its velocity is mirrored on the
  surface normal at 0.9 of its speed, the other three take the average of theirs and that,
  and the body is moved to 0.05 off the surface; two passes put the 6 edges back to length
  2; velocity.z -= 32 x dt. Bodies whose centres are closer than 2 bounce apart
  (`ClBodyManager::collide`). The piece follows its body (`ClTetraBody::updateProp`
  0x246f80): each frame its matrix is replaced by a rotation that turns the piece's Y axis
  onto n, the unit normal of the body's face (p0, p1, p2) (axis n x Y, angle 2 pi -
  acos(n . Y), the game's own sine / arcsine series; row vectors, Y x M = n), placed at the
  body's centre (minus the prop's position) - so the spin about n is not shown, and the
  part matrix's scale only holds until the body first moves. `tools/formats/debris.py` is a
  reference simulation (flat floor): a Rohan 1 chest hit by Blast_Smash hops ~1 unit, lands
  within 0.8 s and skids out to ~9 units in 4 s.
- **Blasts** (`ClBlastManager` 0x24d960-0x24dd70, pool of 32; `ClBlast::applyBlastToPos`
  0x24d4f0; parameters from the blast database, tag 940 "DBDB", record 0x4c bytes:
  BLAST_NAME, _ID, _MAX_DAMAGE, _AMB_PRESSURE, _PEAK_PRESSURE, _PRESSURE_DECAY, _SPEED,
  _SURFACE_AREA, _INFLECT_TIME, _TERMINATE_TIME, _MAX_RADIUS and five _IMMUNE flags): a
  shock front leaves the centre at SPEED (1000); a point at distance d is pushed while
  d / SPEED <= t <= d / SPEED + TERMINATE_TIME with the Friedlander wave p = AMB + PEAK x
  e^(-DECAY f) x (1 - f), f = (t - d / SPEED) / INFLECT_TIME (positive for 0.5 s, then a
  weak pull), push = direction x p x SURFACE_AREA (added to the velocity each frame);
  damage = MAX_DAMAGE x p / PEAK x (1 - min(d, MAX_RADIUS) / MAX_RADIUS). 12 blasts: Smash
  (peak 5, radius 6), Explode_Small / _Large, Explode_Bomber, Weak_Bomber, Orc_Cart,
  Big_Damage, Arrow_Explode, GANDALF_SUPER (heroes, fellowship and NPCs immune),
  Boulder_Explode, LavaBomb_Explode, Bomber_Gibs. Created by `ClGameObj::Die`, projectiles
  (boulders, lava bombs), the game mode and the Lua command SetBlast.
  Weapons at (0, 0, 0) (1,518 of 10,092 records) are not in the level; scripts hand them out.
- type 24 "siegeLadderObj" (`createSiegeLadder` 0x112850, Helm's Deep levels 17TOP1 /
  18HOLE1): `+0x28` position, `+0x34` rotation (tilted about -0.3 rad against the wall),
  `+0x40 float scale[3]`, `+0x4c` float (27), `+0x50` prop, `+0x54` texture.
- types 14 pickups, 16 cinematics and 17 projectiles also name props (with their textures a
  few fields later) but are spawned at run time: no fixed place.

`props.py` writes every prop on its own, `placed_props.obj` per level and
`placed_props_damaged.obj` (damage-stage models, 124 placements),
`placed_props_destroyed.obj` (the breakables' destroyed models, pieces at their starting
places; check: the pieces fill exactly the box of the intact prop, e.g. Rohan 1's chests
and barrels to 0.1 units), in the same
coordinates as `world.obj` (load both to see the level with its scenery). Check: in Rohan
1, the median gap between a placed prop's base and the ground under it is 0.19 units; for
the weapons 0.0 - 0.1 units (Rohan 1, 17TOP1, Weathertop).

## 3d. Particle effects - `tools/formats/pfx.py`

Tag 700 (`ClPfxMachine::initialize` 0x22bd80; pool of 2048 particles of 0x90 bytes):
- header: magic "arps" / "arxb", `u32 13`, `u32 size`, `+0xc` effect count, `+0x10` texture
  block ("ptex"), `+0x14` prop count, `+0x18` prop table `{u32 hash, u32 prop offset (an
  ordinary prps / prxb prop), u32 texture offset}`, `+0x1c` effect table `{u32 effect id
  (the number `generateParticle` is called with, e.g. ENEMY_DESTROY_PARTICLE_ID), u32
  offset of 8 emitter slots}`.
- emitter: `{u32 emit, u32 tick (optional), u32 second tick (optional), u32 kill, u32
  settings}`; each function block = `{u16 function id, u16, u32 (function pointer, set at
  load), parameters}`. Function ids (`ClPfxMachineFuncs::getFunction` 0x1a6680): 1000
  emitFountain, 1001 emitCircle, 1002 emitEllipsoid, 1003 emitFountainTrail, 1004
  emitFountainGeometry, 1005 emitLightning, 1006 emitLineSequence, 1007 emitFountainQuad,
  1008 emitFountainNoPosVel, 1009 emitFountainNoPos, 1010 emitCircleQuad; 2000 tickGravity,
  2001 tickScale, 2002 tickAlpha, 2003 tickGeneral, 2004 tickGravityTrail, 2005
  tickGravityGeometry, 2006 tickLightning, 2007 tickGravityQuad, 2008 tickGravityNoChange,
  2009 tickGravityZGrav, 2010 tickGeneralGravity, 2011 tickGeneralGravityNoChange, 2012
  tickGeneralGravityZGrav; 3000 killAge, 3001 killAlpha, 3002 killScale.
- parameters decoded: emitFountain `+8 velocity min[3], +0x14 max[3], +0x20 position
  min[3], +0x2c max[3]` (each component uniform random, turned into the emitter's frame
  unless settings flag bit 3 / 4; new particles spread along the emitter's move this frame;
  count per frame = rate x accumulated time, capped at max particles); emitFountainNoPos
  the velocity part only. tickGeneral `+8 alpha fade-in end, +0xc fade-out start, +0x10 size
  grow end, +0x14 shrink start` (fractions of the particle's life); tickGeneralGravity the
  same + `+0x18 acceleration min[3], +0x24 max[3]` (random per particle per frame), `+0x30`
  drag (v += v x drag x dt), `+0x34` wind (v += wind x factor x 20 x dt; ClWind);
  tickGeneralGravityZGrav the ramps + `+0x18` gravity z; tickGeneralGravityNoChange the
  ramps only. emitEllipsoid `+8 radius min[3], +0x14 max[3], +0x20 / +0x28 yaw min / max,
  +0x24 / +0x2c pitch min / max (degrees; spherical coordinates with the game's sine
  series), +0x30 velocity min[3], +0x3c max[3], +0x48 centre[3]`. emitFountainQuad (freely
  turning 3D cards) `+8 velocity min / max, +0x20 position min / max, +0x38 rotation
  min[3] / +0x44 max[3] (degrees), +0x50 spin min[3] / +0x5c max[3]`; tickGravityQuad `+8
  gravity[3]` (VU0 code, also turns the cards). killAge `+8` maximum age (a particle also
  dies after its own lifetime); killAlpha `+8` minimum alpha. Mesh particles:
  emitFountainGeometry = the emitFountainQuad layout + `+0x68 u32` prop index (into the
  file's prop table; all 1,632 in range), tickGravityGeometry `+8 gravity[3]` (and rotation
  += spin x dt). Trails: emitFountainTrail = the emitFountain layout + `+0x38 u32` trail
  length (3-10 segments), tickGravityTrail `+8 gravity[3]`. Lightning: emitLightning `+8 /
  +0x14 start min / max[3], +0x20 / +0x2c end min / max[3], +0x38 / +0x44 bend jitter min /
  max[3], +0x50 u32 segments (3-5), +0x54[3], +0x60[3], +0x6c` (the last three handed to the
  bolt, not read further); tickLightning `+8 / +0x14 jitter min / max[3], +0x20` re-strike
  interval (s): when it elapses the bolt's points are placed again along start-end with
  random offsets in the jitter box. tickGravity `+8 / +0x14 acceleration min / max[3],
  +0x20 drag, +0x24 wind`; tickGravityNoChange no parameters; tickGravityZGrav `+8`
  gravity z; tickScale / tickAlpha `+8` in-end, `+0xc` out-start; emitLineSequence `+8`
  point A[3], `+0x14` point B[3], `+0x20 / +0x2c` velocity min / max[3], `+0x38` step
  along the line per particle (e.g. a 50-unit vertical beam); emitCircle `+8` radius,
  `+0xc` angular speed (degrees / s), `+0x10 / +0x1c` velocity min / max[3] (checked
  by the port: the angle is the pattern's +0x8c, kept in 0..360; the line's t is +0x8c too);
  emitCircleQuad = the emitFountainQuad layout + `+0x78 / +0x7c` radius x / y (position +=
  (rx cos a, ry sin a)), `+0x80` angular speed (degrees / s), the cards turned to face
  along the circle.
- settings (ClPfxPatternParams, `initializeBasicParticle` 0x1fa4f0 / `initializeBillboard`
  0x1fa200): `+0` start colour RGBA, `+4` end colour RGBA (each particle gets a random mix),
  `+8 / +0xc` size min / max, `+0x10 / +0x14` lifetime min / max (s), `+0x18 u16` rate per
  second, `+0x1a u16` max particles, `+0x1c` render byte - high nibble blend
  (`renderUnsortedBillboardParticles` 0x228bd0, GS formula ((A - B) x C >> 7) + D): 0 =
  normal alpha (Cs - Cd) x As + Cd, 1 = additive Cs x As + Cd, 2 = Cs - Cd (unused); low
  nibble 2 = the emitter draws props - `+0x1e` flags (bit 0 / 1 random U / V flip, bit 3
  world space, bit 4 velocity not rotated), `+0x28 u8` frame count, `+0x29` frame flags
  (random frame, bit 3 cross-fade between two frames), `+0x30 u32` frame indices.
  Particle record: position, velocity, RGBA, current alpha +0x2c, size +0x34 (start
  +0x38), age +0x3c, lifetime +0x40.
- textures: PS2 "ptex" = `u32 magic, u32 atlas texture offset` + frames `{float u0, v0, u1,
  v1}` (frame k at +8 + 16 k) of one atlas (Rohan 1: 512 x 256, 171 frames; frame 5 is the
  whole atlas). Xbox "ptex" = `'ptex', u32 1, u32 count, u32 data base` + count ordinary
  Xbox texture headers (0x80 bytes, data offsets from the base); header `+0x44` = the frame
  number the texture stands for - the Xbox keeps only the frames effects use (Rohan 1: 70
  textures, 69 of 32 x 32 and one of 128 x 128, covering all 61 frames in use). Checked:
  Xbox texture for frame n = PS2 atlas rectangle n, picture for picture.
- PS2 and Xbox effects have the same structure; 35 of 63 levels carry identical effects,
  the others differ in per-console tuning (colours, fade start, max particles, sizes).
`pfx.py` writes `<bundle>_pfx.json` (effects, emitters, functions with named parameters,
settings, frames), for the PS2 `<bundle>_atlas.png` and for the Xbox
`<bundle>_frames/frame_NNN.png`; run over both discs: 130 files, 18,328 effects, 44,278
emitters, 0 errors; every function block gets named parameters (a few fields only by position:
emitLightning `+0x54 / +0x60 / +0x6c`). `pfxsim.py` is a reference simulation of one effect (the common emit /
tick / kill functions, colours, ramps, blending, frames; still emitter, no wind) drawn
side-on: Rohan 1 effect 6 comes out as a small fire with sparks and a rising smoke column,
effect 53 as a cloud of burning puffs (the simulation skips trails, lightning and mesh
particles).

Checked against the Xbox code by the C port (src/game/fx, oracle `pfx`, 2026-11-25):
- Confirmed: the function ids, the parameter offsets of the ported functions, the ramps
  (fade / grow in until in_end, out after out_start, as fractions of age / life), the random
  acceleration per particle per frame, drag (v += v x drag x dt), wind (v += wind x factor x 20
  x dt, ClWind's vector), the emission count (rate x accumulated time, capped at max particles,
  the leftover time kept) and the spread of new particles along the emitter's move.
- Xbox settings (`+0x1c` is one u32): byte 0 = the render byte (low nibble: 0 billboards, 1
  trail heads, 2 props, 3 lightning, 4 quads - killElement frees a trail with the head for 1 /
  3, tickGravityQuad only runs for 4), byte 1 = start rule (low nibble) and stop rule (high
  nibble): 1 at once, 2 never, 3 after `+0x20` / `+0x24` seconds (start: time since the system
  started >= it; stop: the pattern's own time), 4 / 5 / 6 once pattern [`+0x20` - 1] has
  particles / stops / is dead (no level uses 4-6); byte 2 = bit 0 / 1 random U / V flip (the
  particle's V byte is 1 unless the flag is set and the draw says 0), bit 2 fade out (alpha
  -= 0.25 / s) while stopping, **bit 3 = particles in the emitter's space** (not world space:
  new particles are not moved by the emitter's position and rotation; the bounds then add
  them), bit 4 velocity not turned.
- Xbox frames: `+0x28` u32 = count (low byte) + 0x100 no animation (a random frame is picked at
  birth), 0x200 stop at the last frame (else wrap), 0x400 animate from a random start frame;
  `+0x2c` time per frame; an animated particle shows frame int(age / frame time x count) and
  cross-fades to the next by the fraction (a byte, x 255). After loading, the frame numbers
  are indices into the "ptex" textures (in place).
- Xbox particle (0x80 bytes): +0 position, +0x10 velocity, +0x20 RGB, +0x2c alpha, +0x30 next,
  +0x34 size, +0x38 size at birth, +0x3c age, +0x40 life, +0x44 alpha at birth, +0x48 U flip,
  +0x49 V flip, +0x4a frame, +0x4b next frame, +0x4c random start frame, +0x4d cross-fade; a
  particle dies when the kill function says so (killAge: age > max or age > life; killAlpha /
  killScale: alpha / size below the value).
- System header light fields: +0x20 bits 8-11 light kind, 12-15 what the fade changes (0 / 2
  radius, 1 colour), +0x22 / +0x23 start / stop rule (1-3 as above; lights compare with >),
  +0x25..0x27 colour (b, g, r), +0x28 radius, +0x30 / +0x34 fade in / out (s), +0x38 offset.
- Quads (render kind 4; checked by the port): angles (+0x38 / +0x44 min / max) and spin
  (+0x50 / +0x5c) are in degrees; a new card's random angles are turned into a matrix (x, y,
  z Euler angles), multiplied by the emitter's matrix and read back as angles, so the cards
  follow the emitter's rotation; spin (degrees / s) is drawn once. tickGravityQuad: velocity
  += gravity (+8[3]) x dt, angles += spin x dt; it only acts when the render kind is 4, and its
  bounds hold the card centres only. emitCircleQuad: the circle angle lives in the pattern
  (+0x8c, kept in 0..360), turns by +0x80 degrees / s, and each new card in a frame is placed
  a share further along; position += (rx cos a, ry sin a) with rx / ry at +0x78 / +0x7c. The
  cards are **not** turned to face along the circle (only their random angles and the
  emitter's matrix count).
- emitEllipsoid (checked by the port): the pitch is measured from the z axis - x = rx sin(p)
  cos(y), y = ry sin(p) sin(y), z = rz cos(p) (then + the centre), with x87 sin / cos, not the
  plane-based form above. emitLightning: a head plus (segments - 1) points from the head to a
  random end, each point jittered (+0x38 / +0x44 box) except the last; the bolt is not turned
  with the emitter. tickLightning strikes again every +0x20 seconds (same jitter box at +8 /
  +0x14); +0x54 / +0x60 / +0x6c go to the head (+0x58 / +0x68 / +0x7c) for the renderer.
- pfxsim.py simplifications the port does not make: the colour mix, size and life are drawn
  in that order from the one SfRandf sequence; the first fade test uses the unrounded age /
  life, the others its float.

## 3e. Path maps - `tools/formats/pathmap.py`

Tag 950, the enemies' walk maps (`PathMapManager::BuildPathRooms` 0x14ac40, path finding
`CPathRoom::FindPath` 0x14c840):
- `u32 room count`, then per room: `float cell size` (0 = no grid: then only `float
  box[6]`), `u32 columns, u32 rows, float box[6]` (min x, y, z, max x, y, z), columns x rows
  cell bytes (rows along +y, columns along +x from the box minimum), padded to 4. Cells are
  2 x 2 units. A cell byte holds four 2-bit wall weights (`CPathRoom::GetWeightFromMap`
  0x14e690; a dynamic overlay of the same form marks occupied cells): bits 7-6 the +y
  side, 5-4 +x, 3-2 -y, 1-0 -x; 0 = open, 255 = closed (the side assignment is from the
  data: walls face the closed or outside neighbour, e.g. 1,092 of 2,045 bits 7-6 walls in
  Rohan 1 have a closed cell on +y, against 235 on -y).
- `u32 door count`, doors of 11 floats `{x0, y0, z0, x1, y1, z1, normal[3], 2 more}`: a
  vertical rectangle between the two points (also made into 4 collision triangles).
- per room `u32 link count`, then per room its links `{u32 door, u32 neighbouring room}`;
  then a room x room table of `u32` counts (1 for each pair of different rooms) and per
  pair that many route entries `{u32 link (which of the start room's links to take first),
  u32 door (the door through which the target room is finally entered), float distance
  (walking distance between those doors, 0 for neighbours)}`: a next-hop table for path
  finding. All 9,456 entries on both discs name a valid link and door.
Checks: the parse ends exactly at the end of every file; in Rohan 1 all 15 doors lie in the
boxes of the two rooms they join, and the walls draw the outlines of the valleys and
paths. `pathmap.py` writes `<bundle>_pathmap.json` and a top-down PNG (open cells green,
walls white, closed cells red, doors yellow); 104 path maps on both discs, 0 errors.

## 3f. Cutscenes - `tools/formats/cinematics.py`

Tag 750, the in-engine cutscenes ("brxb", played by `ClBard`; `ClBrx::verify` 0x230aa0,
`ClBard::ClData::interpret` 0x236a60):
- header `'brxb', u32 4 (3 accepted), u32 size, u32 instruction stream offset`, flags at
  `+0x18 / +0x19`; instructions `{u16 size, u16 opcode, payload}` until opcode 0x100.
- control: 0x100 end, 0x101 wait (float **milliseconds**; instructions after it start
  then), 0x107 voice stream name (preloaded, e.g. "RO1_IGC4"), 0x108 start the voice
  (the game waits until it is loaded). The rest go through `scOpcodeFuncs` (opcodes at
  0x376360, handlers at 0x3597e8, 41 entries): 0x200 cameraTranslate, 0x201 cameraRotate,
  0x202 cameraFov; 0x300 actorCreate, 0x301 actorRegisterAnimation, 0x302 actorTranslate,
  0x303 actorRotate, 0x304 actorSetTargetPosition, 0x305 actorSetTargetRotation, 0x306
  actorDoAnimation, 0x307 actorMouthAnimation, 0x308 actorTorsoAnimation, 0x309
  actorHoldProp, 0x310 actorHoldParticle, 0x311 actorHeroCreate, 0x312 actorPlaySoundFX,
  0x313 actorInstaDeath, 0x314 actorShimmer, 0x315 actorOnFire, 0x316 actorDustKickup,
  0x317 actorWeaponTrail, 0x318 actorElectrify; 0x400 particleCreate, 0x401 particleOnOff,
  0x402 particleTranslate, 0x403 particleRotate; 0x500 propCreate, 0x501 propTranslate,
  0x502 propRotate, 0x503 propGravity; 0x600 lightCreate, 0x601 lightOnOff, 0x602
  lightTranslate, 0x603 lightColor, 0x604 lightRange, 0x605 lightAttenuation; 0x700
  screenFade, 0x701 screenMotionBlur, 0x702 screenSloMo, 0x703 screenLetterbox; 0x800
  rumbleOnOff.
- camera tracks (`ClBrxInterpolator` set3d 0x231d80 / set4d / set1d): cameraTranslate
  `{u32 camera, u32 interpolation (5 = B-spline), u32 key count, u32}` + keys of 0x20 bytes
  `{u32 flags, float time ms, float position[3], float delta[3]}` (delta = the step to the
  next key); cameraRotate `{u32, u32 key count}` + keys of 0x28 bytes `{u32, float time
  ms, float quaternion[4], float derivative[4]}`; cameraFov `{u32 key count}` + keys `{u32,
  float time ms, float degrees}`.
- other commands (field layout from the handlers and the data): key tracks share the
  header `{u32 object, u32 interpolation, u32 key count}` with 3D keys `{u32, float ms,
  value[3], delta[3]}` (actor / prop / particle / light translate, actorSetTargetPosition,
  lightColor), quaternion keys `{u32, float ms, quat[4], derivative[4]}` (actor / prop /
  particle rotate; actorSetTargetRotation without the interpolation word) or 1D keys `{u32,
  float ms, value}` (lightRange, lightAttenuation; screenFade / SloMo / MotionBlur /
  Letterbox without the object word - e.g. a fade from 1 to 0 over 1,470 ms). Fixed
  records: actorDoAnimation `{actor, animation (0x8000 + slot), float rate, a, b}`,
  actorMouthAnimation `{actor, animation, rate, a}`, actorRegisterAnimation `{actor,
  animation set}`, actorPlaySoundFX `{actor, sound id}` (the game's sound ids), on / off
  switches `{object, on}` (particle, light, prop gravity, shimmer, fire, electrify),
  rumbleOnOff `{motor, strength, seconds}`, actorHoldParticle `{actor, effect id, a, on}`,
  actorWeaponTrail `{actor, on, r, g, b, alpha, length}`, actorHoldProp `{actor, asset a,
  asset b, a, b, c, on}`, particleCreate `{effect id, handle, position[3], rotation[3],
  a}`, propCreate `{asset a, asset b, a, handle, hash, position[3], rotation[3], b}`,
  actorCreate `{asset a, b, c, a, b, scale, handle, hash, position[3], rotation[4]}`,
  actorHeroCreate `{assets a-d, a, scale, hero, always, handle, hash, position[3],
  rotation[4]}` - hero 1 = whoever is played, 2 / 3 / 4 = a given Fellowship hero
  (compared with `ClGameConfig::getHero`; 0x234340); always 0 = only if that hero is the
  one played, and then the player's own character is used (the asset fields are unused
  placeholders), 1 = create it from the listed model, animation set and textures. The asset fields are indices into a table held by the object record
  (type 16 "cineObj..." / "cine_3_loading_bombs" ...) that starts the cutscene (`ClBard::start`
  0x238370 takes it from ClBardParams +0x14 / +0x18): `u32 count`, then `{u32 index (count - 1
  .. 0), u32 asset hash}`; `actorCreate` resolves through `retrieveAsset` to model (tag 100),
  animation set (150) and texture (300), actorHeroCreate to model, animation set and two
  textures, propCreate / actorHoldProp to prop (200) and texture (300). Over all 1,192
  cutscene copies every field resolves to the same asset kind; the 192 hero-creation
  commands whose fields point at a cutscene are exactly the ones with always = 0.
  Check:
  every object a command acts on was created earlier in the same cutscene (0 exceptions
  over all 372); 99 % of the instructions decode into named fields (the rest: end /
  playVoice without payload, lightCreate, a few letterbox / attenuation records).
Checks: all 372 cutscenes (both discs) parse to their end with no unknown opcode; every
one of the 3,706 camera tracks ends within its cutscene; lengths 7.3 s typical, 33 s at
most. `cinematics.py` writes each as JSON (with the cutscene's object name and the resolved
asset hashes) and as a text timeline.

## 4. Sound - `tools/formats/sound.py`

| file | platform | layout |
|---|---|---|
| `SOUND/<level>.MSH` + `.MSB` | PS2 | effect bank: MSH = `{u32 file size (padded to 64), u32 ? (4..52), u32 count}` + count x `{u32 size, u32 sound id, u32 offset in MSB, u32 rate}`; MSB = mono SPU ADPCM. 23 banks |
| `SOUND/*.MIB` (+ `.MIH`) | PS2 | 669 streams (music, ambience, speech): raw SPU ADPCM, 1, 2 or **4** channels (the level music is 4-channel), each channel in turn for one block of `interleave` bytes (23,040 - 32,768). `STRMHDRS.HDL` ("FSTR" {u32 1, u32 count 537, u32 0}, then 537 x 20 bytes `{u32 name hash, u32 header offset from the file start, 12 bytes 0}`; headers `{0x40, 0x20/0x24, channels, rate, interleave, ..., +0x40 / +0x44 counts of extra tables}`) holds every stream's parameters. Name hash (`ClMStream::getHeaderData` 0x1fa040): the database hash `h = h + c + (h << (c & 7))` over `"<name>.mih"` in lower case (format string 0x373990 `"%s.MIH"`, lower-cased after the last slash). It matches 514 streams; 23 entries belong to long names that the disc stores 8.3-shortened (`AMO~VO12`), and 132 streams have no entry (the tool then detects stereo from the block seams). `TOPCELEB.MIH` is the 0x40-byte header for that one stream. Checked: the 4-channel files are whole multiples of 4 x interleave and show clear seams at that block size; detection alone had been wrong for 245 streams. **Rest of the header** (`ClMStream::processHeaderData` 0x1f8200, `tickPlaying` 0x1f75c0, `setTrackVol` 0x1f6930): `+0x40` track count, `+0x44` cue count, `+0x48` fade-in ms of the next track, `+0x4c` switch time ms (= the track length), `+0x50` fade-out ms; `+0x54` tracks `{u32 volume group, u32 channels}` - group 0 = music (master x music volume), 1 = effects (master x sfx x in-game sfx), 2 = voice; then cues `{u32 time ms, u32 fade-out ms}`. The 4-channel level streams are a stereo **music** track plus a stereo **effects** track (108 streams). Music changes: the next track is queued and the switch waits for the next cue point (or the switch time), then the old one fades out over the cue's time while the new one fades in (60 streams have cues, e.g. 01WEALT1: one cue at 71.4 s, 4 s fade). Scripts fade single tracks with the Lua command `SndSetTrackVolume(index, group, volume, time, flag)` (0x1edee0; index = n-th track of that group, 4 = all; group 3 = all; flag non-zero = streams left alone). `sound.py` writes these settings as `<name>.json` next to each WAV |
| `SOUND/WB_<level>.xwb` | Xbox | XACT wave bank "WBND" v1 (in memory): `+0xc count`, `+0x10 name[64]`, entries at 0x50: `{u32 format, offset, length, loop start, loop length}`; format bit 0 = ADPCM, bits 1-3 channels, bits 4+ rate (8000-44100). 15 banks |
| `SOUND/S_WB_<level>.xwb` | Xbox | streamed bank "WBND" v2: `+16 entries offset`, `+20 entries length`, `+32 data offset`; 24-byte entries `{flags, format, offset, length, loop start, loop length}`; format bits 0-1 tag (1 = ADPCM), 2-4 channels, 5-30 rate (44100 / 48000). 15 banks, 2 GB |
| `SOUND/*SB_*.xsb`, `*.tbl` | Xbox | XACT sound banks ("SDBK" v5, cue names) and the game's sound tables; no audio. `<level>.tbl` (`ClSoundXbox::loadSoundInRAMBank` 0xef280): `{u32 0xDEADBEEF, u32 count, count x {u32 sound id, u32 value}}` - in 13 files value = the wave index in `WB_<level>.xwb` (how the Xbox finds a game sound id), in 01WEAT1 / 02GATE2 it is the offset of the sound's **name** (names follow the table). The ids are the game's sound ids, the same as the PS2 `.MSH` ids and shared between levels (1 = AragornVoxAttack5), giving names to 167 ids. `sound.py` names files `<id>_<name>.wav` (PS2) and `<wave>_id<id>_<name>.wav` (Xbox). 85 % of the sounds have the same length on both consoles; the rest are trimmed differently. A cue does not hold its wave but a sound (2026-12-02): header u16 sounds +0x1a, u16 cues +0x1c; cues at 0x30, 16 bytes `{u16 flags, u16 sound, u32 name offset, i32 -1, u32}`; then the sounds, 20 bytes: u32, ..., flags at +0xb - with 8 the u32 is the wave (played once), without it the offset of `{u8 1, u24 offset of the event}`, event `{u32 time, u8 4, u8, u16 starts again (0xffff for ever), u16 wave, u16 bank}`. The Xbox stream bank `S_SB_<level>.xsb` names the streams: each PS2 4-channel track is two stereo Xbox waves, `<name>` and `<name>_AMBIENT`. The PS2 stream timing (switch time, cue points with fades) is in `Default.xbe` too (level list at file offset 0x1d2c94 `{name list, "S_WB_<level>", count}`, records `{char *name, u32 switch ms, u32 cue count, u32 *cue times, u32 *cue fades}`, e.g. 01WEALT1 77519 / 71424 / 4000 - the same values) |

SPU ADPCM: 16-byte frames `{shift | filter << 4, flags, 14 bytes = 28 samples}`. Xbox ADPCM
= IMA ADPCM in 36-byte blocks per channel (header `i16 sample, u8 step index, u8 0`, then 64
samples; stereo data interleaved in 4-byte groups) -> 65 samples per block.

Checks: PS2 and Xbox versions of the same effect bank decode to the same sounds (01WEAT1:
71 + 71, per-sound loudness within 2 %); PS2 stream lengths match the Xbox ones (e.g.
59.8 s / 59.7 s). Decoded in full: `01WEAT1.MSH`, `01WEALT1.MIB`, `02G2BASE.MIB`,
`02GATE2.MSH`, `TOPCELEB.MIB` (stereo), `WB_01WEAT1.xwb`, `S_WB_INTRFACE.xwb`.
Check run over both SOUND folders (every bank parsed, first block of each sound decoded):
see the run results at the end.

**For the Vita:** the Xbox banks cover every level (the PS2 has some extra banks:
02GATE1, 03HALL1/2, 13AMON2, 14FANG1/3, E3YARD1, INNERCY, SOUNDT~1); Xbox streams are 44.1 /
48 kHz stereo, the PS2 ones mostly mono. Either converts to WAV / Vita-friendly formats with
`sound.py`; Xbox is the better source for streams, effects are equal.

## 5. Videos - `tools/formats/video.py`

| | Xbox `FMV/*.bik` (35) | PS2 `FMV/*.FMV` (38) |
|---|---|---|
| container | Bink "BIKi" | EA chunks: `FHDR` (+0x0c u16 640, u16 448), `MPCh` = one MPEG-2 picture each, `VBLK` = audio |
| video | 640x480, 29.97 fps | MPEG-2 640x448, 30 fps ("Encoded with MPEG Gimex module"), same frame counts (WEA1_2: 1023 on both) |
| audio | Bink audio, 48 kHz stereo (1 track; `death.bik` has none) | VBLK: SPU ADPCM, 48 kHz stereo, each 0x4000-byte VBLK = 0x2000 bytes left + 0x2000 bytes right |
| size | 1.7 GB | 1.2 GB |
| extra | - | NEWLINE, SFSLOGO, TITLECRD (logos / title card) |

The VBLK layout was found by comparing the loudness curve of each candidate layout with the
Xbox audio of the same clip (WEA1_2): stereo / 0x2000 / 48 kHz matches at 0.98, mono or
other block sizes at most 0.94, other rates below 0.45.

**Source: the Xbox Bink files** (full 640x480, better audio) plus the three PS2-only clips.
**Output:** MP4, H.264 Main profile level 3.1, yuv420p, CRF 20 (max 3 Mbit/s), AAC-LC
160 kbit/s 48 kHz stereo, `+faststart` - for the Vita's hardware decoder (sceAvPlayer).

**ffmpeg:** already on this PC from another port (MSYS2, `C:\msys64\mingw64\bin\ffmpeg.exe`,
version 9.0.2 with libx264; reads Bink and EA MPCh). `video.py` finds it by itself; it reads
the PS2 picture stream with ffmpeg's `ea` demuxer and decodes the VBLK sound itself
(ffmpeg does not take it), then muxes both.

Result: **38 videos (35 Xbox + 3 PS2-only), 0 errors, 420 MB in total** (much smaller than
the 1.7 GB of Bink files). Checked: frames look right; TITLECRD is almost black in the
original too (average brightness 16-19 of 255) and its sound is silent.

## 6. Tool runs (both discs)

Regression run of every exporter over both discs on 2026-11-22 (after the last format
change): all 0 errors, every count as below.

| tool | input | result |
|---|---|---|
| `textures.py all` | 162 bundles (PS2 + Xbox, levels + UI) | 24,080 textures, 4,367 distinct PNG, 0 errors |
| `world.py xbox` | 56 Xbox level bundles | 56 worlds -> glTF + OBJ with light maps, water (4,440 patches), plants (22,120), sky box, clouds, rain / snow data; 0 errors |
| `anims.py --check all` | 162 bundles (PS2 + Xbox) | 1,540 animation sets, 44,099 animations, 0 errors |
| `chars.py xbox` | 79 Xbox bundles | 697 models (464 with skeleton + animations, 16,410 clips), 0 errors; the other 233 have no actor record naming an animation set (front-end models, props carried by actors) and are exported unrigged |
| `cloth.py xbox` | 56 Xbox level bundles | 2 cloth sheets (14FANG2, each hero version), simulated with wind, stable, 0 errors |
| `pfx.py all` | 162 bundles | 130 particle files, 18,328 effects, 44,278 emitters, 0 errors |
| `pathmap.py all` | 162 bundles | 104 path maps, 0 errors |
| `cinematics.py all` | 162 bundles | 372 cutscenes, 66,099 instructions, 0 unknown opcodes, 0 errors |
| `text.py all` | 162 bundles | 10,359 strings, 574 subtitle assets, 11 fonts, 0 errors |
| `dbdb.py all` | 162 bundles | 7 databases (910-980), one version per platform with identical content; 366 records; 0 errors |
| `props.py xbox` | 79 Xbox bundles | 2,176 props (2,132 with a texture), 9,990 placed in levels (scenery, weapons, ladders), 0 errors |
| `ps2world.py ps2` | 83 PS2 bundles | 60 worlds -> OBJ (e.g. Weathertop 29,840 vertices / 17,243 triangles / 95 textures), vertex totals = header, 0 errors |
| `ps2props.py ps2` | 83 PS2 bundles | 2,310 props, 10,170 placed in levels, 0 errors |
| `ps2chars.py ps2` | 83 PS2 bundles | 827 models (592 with skeleton + animations, 19,527 clips), 0 errors |
| `video.py` | 35 Xbox `.bik` + 3 PS2-only `.FMV` | 38 MP4, 0 errors, 420 MB |
| `sound.py --check all` | PS2 SOUND: 23 effect banks + 669 streams | 692 files, 3,596 sounds, 0 errors (streams: 376 mono, 182 stereo, 111 4-channel; 22 stereo ones detected without a table entry; 514 `.json` with tracks, fades and cue points) |
| | Xbox SOUND: 15 + 15 wave banks | 30 files, 3,187 sounds, 0 errors |

Extracted outputs (in `out/`, not in git): `out/textures/<platform>/<bundle>/*.png`,
`out/world/<bundle>/world.obj` (+ `.mtl`, `.png`), `out/ps2world/<bundle>/world.obj` +
props, `out/ps2chars/<bundle>/*.gltf`, `out/sound/<platform>/<bank>/*.wav` (+ `MIB/*.json`),
`out/video/*.mp4`, `out/chars/<bundle>/*.gltf`, `out/text/<platform>/`, `out/dbdb/*.json`,
`out/pfx/<platform>/`, `out/pathmap/<platform>/`, `out/cinematics/<platform>/`.

## 7. Open points

- Xbox ripple water: fully read from the code and simulated (`ripple.py`); compare its look
  with the original once the port draws it.
- Xbox renderer helpers, for later reads: 0xe2000(n) = vertex shader n (67, created by
  0xe2030 from tables 0x1c2c20 / 0x1c2d30), 0xe1fc0(n) = pixel shader n
  (D3DPIXELSHADERDEF pointers at 0x1bce20; `tools/formats/xbps.py` prints them),
  0x117ad0 = set texture, 0x116a40 = vertex shader constant (ECX register, EDX data),
  0x1184e0 / 0x118440 = indexed draws, 0x1181a0 = draw from user memory, 0x114f20 = cull.
- Things best checked once the port runs next to the original (TooTawersRecomp oracle):
  the items above that say "assumed" or "not checked".
