"""Sort every function of SLUS_205.78 into port categories (estimate of what to port).

    python -I tools/formats/elfsyms.py SLUS_205.78 tools/formats/out/slus_syms.tsv
    python -I tools/formats/classify_funcs.py tools/formats/out/slus_syms.tsv tools/formats/out/slus_functions.tsv

Categories (first match wins):
  lib_c        newlib libc / libm                                  -> use the platform's libc
  lib_mw       CodeWarrior C++ runtime                              -> compiler provides
  lib_sony     Sony EE kernel, SIF/IOP, file I/O, MPEG/IPU, VU/GS    -> not ported
  lua_vm       Stormfront's trimmed Lua 4.0 VM                       -> port (small, modified)
  lua_binding  w*(lua_State*) script bindings                       -> port (game logic glue)
  ps2_render   VU/VIF/DMA/GS/VRAM/microcode/packet code             -> replaced by GL renderer
  debug        dev menus, remote script debugger, perf bars, cheats -> mostly skipped
  sinit        static initialisers (__sinit_<file>.cpp)             -> become C++ globals
  game         gameplay classes (actors, AI, combat, modes, UI...)  -> port
  engine       everything else (world, anim, collision, sound...)   -> port
"""
import collections
import re
import sys

sys.path.insert(0, __file__.rsplit("/", 1)[0].rsplit("\\", 1)[0])
import demangle  # noqa: E402

LIB_START, LIB_END = 0x2a2fd0, 0x2c8750  # contiguous library block (see RECON.md)

PS2_RENDER = re.compile(
    r"(Gfx|Vif|Dma|Gs[A-Z]|^gs|Vram|VU0|Vu0|VU1|Vu1|Ucode|Microcode|Ps2|PS2|Pbi|TexEnv|"
    r"Packet|Swizzle|IntHandler|InterruptHandler|Scratchpad|Spr[A-Z]|DisplayList|RenderStates|"
    r"Gif|Ipu|Mpeg)")
DEBUG = re.compile(r"(Dev[A-Z]|^Dev|Debug|PerfBar|Cheat|Profile|Console|Alert|DevMenu|"
                   r"Remote|Assert|Exceptions|Version)")
GAME = re.compile(
    r"(Actor|Brain|Enemy|Weapon|Upgrade|Pickup|Combo|Attack|Hero|Aragorn|Legolas|Gimli|Gandalf|"
    r"Frodo|Isildur|Orc|Uruk|Warg|Troll|Ent[A-Z]|Siege|Ladder|Boulder|Ballista|Catapult|"
    r"Encounter|Target|GameMode|Mission|Objective|Score|Stats|Health|Damage|Blast|Projectile|"
    r"Gibs|FrontEnd|Menu|Hud|HUD|Subtitle|Scroller|Credits|Stills|LoadSave|Save|Option|"
    r"Player|Camera|Pad|Rumble|Kill|Spawn|Enemies|Ally|Allies|Arrow|Archer|Horse|Script|"
    r"Trigger|Event|Pfx|Particle|Decal|Flock|Cloth|Rain|Snow|Gate|Door|Lever)")


def category(addr, sym, d):
    if LIB_START <= addr < LIB_END:
        if sym.startswith(("sce", "isce", "_sce", "_ipu", "_mpeg")) or addr < 0x2b4a88:
            if sym in ("_dpfge", "_dpfgt", "_dpflt", "mwInit", "__destroy_arr",
                       "__construct_array", "__register_global_object",
                       "__initialize_cpp_rts", "__ptmf_scall"):
                return "lib_mw"
            return "lib_sony"
        return "lib_c"
    if sym.startswith("__sinit_"):
        return "sinit"
    if sym.startswith(("__arraydtor", "__ptmf", "__construct", "__destroy", "__dt__Q23std",
                       "__RTTI", "__vt")):
        return "lib_mw"
    full = (d["class"] + "::" + d["func"]) if d else sym
    if sym.endswith("__FP9lua_State") or "VerifyArgType" in sym or "VerifyNumArgs" in sym:
        return "lua_binding"
    if 0x107900 <= addr < 0x10dd30 or re.match(r"lua[A-Z_]|lua_", sym):
        return "lua_vm"
    if PS2_RENDER.search(full) or full.startswith(("Sf", "CYo")) and "Draw" in full:
        return "ps2_render"
    if DEBUG.search(full):
        return "debug"
    if GAME.search(full):
        return "game"
    return "engine"


def main():
    rows = [l.rstrip("\n").split("\t") for l in open(sys.argv[1])][1:]
    funcs = sorted((int(r[0], 16), int(r[1]), r[5]) for r in rows if r[2] == "func")
    by_cat = collections.Counter()
    bytes_cat = collections.Counter()
    classes = collections.defaultdict(lambda: [0, 0, ""])
    with open(sys.argv[2], "w", newline="\n") as o:
        o.write("addr\tsize\tcategory\tclass\tdemangled\tsymbol\n")
        for addr, size, sym in funcs:
            d = demangle.demangle(sym)
            cat = category(addr, sym, d)
            by_cat[cat] += 1
            bytes_cat[cat] += size
            cls = d["class"] if d and d["class"] else ""
            c = classes[cls or "(free functions: " + cat + ")"]
            c[0] += 1
            c[1] += size
            c[2] = cat
            o.write("%08x\t%d\t%s\t%s\t%s\t%s\n" % (addr, size, cat, cls,
                                                    demangle.pretty(sym), sym))
    total = sum(bytes_cat.values())
    print("%-12s %6s %9s %6s" % ("category", "funcs", "bytes", "share"))
    for cat, n in by_cat.most_common():
        print("%-12s %6d %9d %5.1f%%" % (cat, n, bytes_cat[cat], 100.0 * bytes_cat[cat] / total))
    print("%-12s %6d %9d" % ("total", sum(by_cat.values()), total))
    print("\n%d classes; largest 40 by code size:" % len(classes))
    for cls, (n, size, cat) in sorted(classes.items(), key=lambda x: -x[1][1])[:40]:
        print("  %-40s %4d funcs %7d bytes  %s" % (cls[:40], n, size, cat))


if __name__ == "__main__":
    main()
