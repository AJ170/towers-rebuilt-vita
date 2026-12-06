# The script VM (Stormfront's modified Lua 4.0)

Sources: PS2 `luaV_execute` (0x10c460, decompiled), `sVarISizes` (0x33f430),
`ClScriptVM::SetScriptData` (0x1ce9a0), `CYoGameData::parseBFFEntries` (0x10eff0).
Tool: `tools/formats/luadump.py` (snapshot reader + disassembler).

## Where the scripts are
- Every level bundle (`WORLDS/*.BF?`) has exactly one asset with tag **400**; it is the first
  asset (file offset 8). UI bundles have none. `parseBFFEntries` passes it to
  `ClScriptVM::SetScriptData`.
- Bundle layout: `u32 9`, `u32 size`, assets..., at file offset `size`: `u32 count` +
  `count` x `{u32 tag, u32 offset (from file start), u32 name hash}`.

## Snapshot format (asset 400)
`u32 n`, `n` x `u32` slot offsets, image. Each slot holds an image offset or -1; the loader
turns it into a pointer (`image + offset`, -1 -> NULL). The image is a **serialized Lua heap**:
- starts with a `lua_State` (Stormfront layout; `+0x38` = globals table `gt`; the loader sets
  `+0x18` = 500 (stack size) and `+0x1c` = `m_aLibFunctions`);
- stock Lua 4.0 `TString` (`hash, constindex, len, nexthash, marked, chars @+0x14`),
  `Hash` (`node*, htag=4, size, firstfree, ...`), `Node` (20 bytes: key, value, next),
  `Closure` (`f` at +0), `Proto` (stock layout: knum, nknum, kstr, nkstr, kproto, nkproto,
  code, ncode (= **bytes**), numparams, is_vararg, maxstack, ..., lineinfo +0x2c,
  lineDefined +0x3c, source +0x40), `TObject` (8 bytes; tags 0 userdata, 1 nil, 2 number,
  3 string, 4 table, 5 function).
- `Number` is **float** (32-bit).
- ~60 closures per level (`create*` object factories, `_ERRORMESSAGE`) hold native
  addresses from Stormfront's offline tool (they built the level) - unusable and unused at
  run time; scripts reach C code through `LIBCALL`.
- Source names survive: `\fusion\prospero2\local assets\worlds\01weat1\01weat1.sia:<line>`.
- PS2 and Xbox snapshots hold the same scripts (same counts per level) with different
  heap layouts, so they are not byte-identical.

## Instruction encoding
Opcode = low 6 bits of the first byte; size from `sVarISizes[op]`:
- 1 byte: opcode only
- 2 bytes (u16 LE): `U = w >> 6` (10 bits)
- 4 bytes (u32 LE): `U = w >> 6` (26 bits), or `B = (w >> 6) & 0x1ff`, `A = w >> 15`
Signed: `S = U - 0x1FFFFFF` (4-byte), `U - 0x1FF` (2-byte). Jumps: `pc_after + S` in bytes.

| op | name | size | arg | notes |
|---:|---|---:|---|---|
| 0 | END | 1 | | |
| 1 | RETURN | 2 | U | |
| 2 | CALL | 4 | A B | B=0xff -> MULT_RET |
| 3 | TAILCALL | 4 | A B | |
| 4 | PUSHNIL | 2 | U | |
| 5 | POP | 2 | U | |
| 6 | PUSHINT | 4 | S | |
| 7 | PUSHSTRING | 4 | U kstr | |
| 8 | PUSHNUM | 4 | U knum | |
| 9 | PUSHNEGNUM | 4 | U knum | |
| 10 | GETLOCAL | 2 | U | (stock PUSHUPVALUE removed) |
| 11 | GETGLOBAL | 4 | U kstr | lookup by the string's stored hash (`luaH_getstrfast`) |
| 12 | GETTABLE | 2 | | |
| 13 | GETDOTTED | 4 | U kstr | |
| 14 | GETINDEXED | 2 | U | |
| 15 | PUSHSELF | 2 | U kstr | |
| 16 | CREATETABLE | 2 | U | **error** "Illegal instruction OP_CREATETABLE" |
| 17 | SETLOCAL | 2 | U | |
| 18 | SETGLOBAL | 4 | U kstr | |
| 19 | SETTABLE | 4 | A B | |
| 20 | SETLIST | 4 | A B | flush size 62 |
| 21 | SETMAP | 4 | U | |
| 22 | ADD | 1 | | |
| 23 | ADDI | 4 | S | |
| 24 | SUB | 1 | | |
| 25 | MULT | 1 | | |
| 26 | DIV | 1 | | (stock POW removed) |
| 27 | MINUS | 1 | | (stock CONCAT removed) |
| 28 | NOT | 1 | | |
| 29-34 | JMPNE JMPEQ JMPLT JMPLE JMPGT JMPGE | 4 | S | |
| 35-38 | JMPT JMPF JMPONT JMPONF | 4 | S | |
| 39 | JMP | 4 | S | |
| 40 | PUSHNILJMP | 1 | | |
| 41-44 | FORPREP FORLOOP LFORPREP LFORLOOP | 4 | | **error** "For loops not allowed in runtime scripts" |
| 45 | CLOSURE | 4 | | **error** "No new closures allowed at runtime" |
| 46 | LIBCALL | 4 | A B | new: `luaD_libcall` - C binding by index (pushed number, e.g. 121) |
| 47 | PUSHINT.s | 2 | S | new short forms |
| 48 | PUSHSTRING.s | 2 | U kstr | |
| 49 | PUSHNUM.s | 2 | U knum | |
| 50 | PUSHNEGNUM.s | 2 | U knum | |
| 51 | ADDI.s | 2 | S | |
| 52 | GETLOCALDOTTED | 4 | A B kstr | new: push local A, then `[kstr B]` |

## Census (luadump.py --check, PS2 .BFA of all 15 levels + 98NLC)
~1.2 M instructions in all languages' bundles; 39 of 53 opcodes used. Most common:
PUSHINT.s, GETLOCALDOTTED, GETLOCAL, LIBCALL, PUSHSTRING.s, JMPNE, SETTABLE, JMP.
29 functions contain CREATETABLE / LFORPREP / LFORLOOP (would raise an error if run) -
find out whether they are ever called.
