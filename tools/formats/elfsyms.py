"""Dump an ELF32 little-endian file's sections and symbols (no external packages).

    python -I tools/formats/elfsyms.py <file.elf> <out.tsv>    # addr, size, type, bind, section, name
    python -I tools/formats/elfsyms.py <file.elf> --sections
"""
import struct
import sys


def read_elf(path):
    d = open(path, "rb").read()
    assert d[:4] == b"\x7fELF" and d[4] == 1 and d[5] == 1, "need ELF32 LE"
    (e_type, e_machine, _, e_entry, e_phoff, e_shoff, e_flags, _, _, _, e_shentsize, e_shnum,
     e_shstrndx) = struct.unpack_from("<HHIIIIIHHHHHH", d, 16)
    secs = []
    for i in range(e_shnum):
        secs.append(struct.unpack_from("<10I", d, e_shoff + i * e_shentsize))
    shstr = secs[e_shstrndx]

    def cstr(off):
        return d[off:d.index(b"\0", off)].decode("latin-1")

    sections = []
    for s in secs:
        name = cstr(shstr[4] + s[0])
        sections.append({"name": name, "type": s[1], "flags": s[2], "addr": s[3], "off": s[4],
                         "size": s[5], "link": s[6], "info": s[7], "entsize": s[9]})
    syms = []
    for s in sections:
        if s["type"] != 2:  # SHT_SYMTAB
            continue
        strtab = sections[s["link"]]
        for i in range(s["size"] // 16):
            st_name, value, size, info, other, shndx = struct.unpack_from(
                "<IIIBBH", d, s["off"] + i * 16)
            name = cstr(strtab["off"] + st_name) if st_name else ""
            sec = sections[shndx]["name"] if 0 < shndx < len(sections) else str(shndx)
            syms.append({"name": name, "addr": value, "size": size, "type": info & 15,
                         "bind": info >> 4, "section": sec})
    return {"entry": e_entry, "machine": e_machine, "flags": e_flags, "sections": sections,
            "symbols": syms, "data": d}


TYPES = {0: "notype", 1: "object", 2: "func", 3: "section", 4: "file"}
BINDS = {0: "local", 1: "global", 2: "weak"}


def main():
    elf = read_elf(sys.argv[1])
    if sys.argv[2] == "--sections":
        print("entry %#x machine %d flags %#x" % (elf["entry"], elf["machine"], elf["flags"]))
        for s in elf["sections"]:
            print("%-16s type %2d addr %08x off %08x size %08x" % (
                s["name"], s["type"], s["addr"], s["off"], s["size"]))
        return
    with open(sys.argv[2], "w", newline="\n") as o:
        o.write("addr\tsize\ttype\tbind\tsection\tname\n")
        for s in sorted(elf["symbols"], key=lambda s: s["addr"]):
            if not s["name"]:
                continue
            o.write("%08x\t%d\t%s\t%s\t%s\t%s\n" % (s["addr"], s["size"], TYPES.get(s["type"], s["type"]),
                                                    BINDS.get(s["bind"], s["bind"]), s["section"], s["name"]))
    print(len(elf["symbols"]), "symbols")


if __name__ == "__main__":
    main()
