// Lay out an Xbox .xbe in a program that was imported as a raw binary (stock Ghidra has no
// XBE loader). Run as a headless -preScript so auto-analysis sees the real layout:
//
//   analyzeHeadless <proj> lotr_xbox -import Default.xbe -loader BinaryLoader \
//       -processor x86:LE:32:default -cspec windows \
//       -scriptPath tools/ghidra -preScript XbeLayout.java <path to Default.xbe>
//
// Creates one block per XBE section at its virtual address (initialised from the file, the rest
// of vsize zero-filled), a block for the image header, labels and disassembles the entry point.
//@category lotr-vita
import java.io.*;
import java.nio.*;
import java.nio.file.*;

import ghidra.app.script.GhidraScript;
import ghidra.program.model.address.*;
import ghidra.program.model.mem.*;
import ghidra.program.model.symbol.SourceType;

public class XbeLayout extends GhidraScript {
    static final int RETAIL_ENTRY_KEY = 0xA8FC57AB;

    @Override
    protected void run() throws Exception {
        byte[] d = Files.readAllBytes(Paths.get(getScriptArgs()[0]));
        ByteBuffer bb = ByteBuffer.wrap(d).order(ByteOrder.LITTLE_ENDIAN);
        if (bb.getInt(0) != 0x48454258) throw new Exception("not an XBE");
        long base = bb.getInt(0x104) & 0xffffffffL;
        int headerSize = bb.getInt(0x108);
        int nsec = bb.getInt(0x11C);
        long secHdr = bb.getInt(0x120) & 0xffffffffL;
        long entry = (bb.getInt(0x128) ^ RETAIL_ENTRY_KEY) & 0xffffffffL;

        Memory mem = currentProgram.getMemory();
        for (MemoryBlock b : mem.getBlocks()) mem.removeBlock(b, monitor);
        AddressSpace sp = currentProgram.getAddressFactory().getDefaultAddressSpace();

        MemoryBlock hb = mem.createInitializedBlock("XBEHEADER", sp.getAddress(base),
            new ByteArrayInputStream(d, 0, headerSize), headerSize, monitor, false);
        hb.setRead(true);

        for (int i = 0; i < nsec; i++) {
            int o = (int) (secHdr - base) + 56 * i;
            int flags = bb.getInt(o);
            long va = bb.getInt(o + 4) & 0xffffffffL;
            int vsize = bb.getInt(o + 8);
            int raw = bb.getInt(o + 12);
            int rsize = bb.getInt(o + 16);
            long nameVa = bb.getInt(o + 20) & 0xffffffffL;
            int no = (int) (nameVa - base);
            int ne = no;
            while (d[ne] != 0) ne++;
            String name = new String(d, no, ne - no, "latin1");
            int init = Math.min(rsize, vsize);
            MemoryBlock b = mem.createInitializedBlock(name, sp.getAddress(va),
                new ByteArrayInputStream(d, raw, init), init, monitor, false);
            b.setRead(true);
            b.setWrite((flags & 1) != 0);
            b.setExecute((flags & 4) != 0);
            if (vsize > init) {
                MemoryBlock z = mem.createInitializedBlock(name + ".bss", sp.getAddress(va + init),
                    vsize - init, (byte) 0, monitor, false);
                z.setRead(true);
                z.setWrite(true);
            }
            println(String.format("%-10s %08x vsize %07x flags %x", name, va, vsize, flags));
        }
        Address ep = sp.getAddress(entry);
        createLabel(ep, "xbe_entry", true, SourceType.IMPORTED);
        currentProgram.getSymbolTable().addExternalEntryPoint(ep);
        disassemble(ep);
        createFunction(ep, "xbe_entry");
        println(String.format("entry %08x, %d sections", entry, nsec));
    }
}
