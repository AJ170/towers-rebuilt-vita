// List the Xbox game code's calls into the XDK libraries linked into Default.xbe (D3D, D3DX, ...):
// one line per (library function, game caller, call count), plus the memory blocks.
//   analyzeHeadless <projdir> lotr_xbox -process Default.xbe -noanalysis -readOnly
//       -scriptPath tools/ghidra -postScript D3DCallers.java <out.tsv>
// Output columns: lib_block, lib_func_va, lib_func_size, caller_va (game .text), calls.
// docs/renderer.md uses it to find the game's drawing code (the D3D8 counterpart of the PS2 renderer).
//@category lotr-vita
import ghidra.app.script.GhidraScript;
import ghidra.program.model.listing.*;
import ghidra.program.model.mem.*;
import ghidra.program.model.symbol.*;
import java.io.*;
import java.util.*;

public class D3DCallers extends GhidraScript {
    @Override
    public void run() throws Exception {
        String out = getScriptArgs()[0];
        Memory mem = currentProgram.getMemory();
        FunctionManager fm = currentProgram.getFunctionManager();
        ReferenceManager rm = currentProgram.getReferenceManager();
        try (PrintWriter w = new PrintWriter(new FileWriter(out))) {
            for (MemoryBlock b : mem.getBlocks())
                w.println("#block\t" + b.getName() + "\t" + b.getStart() + "\t" + b.getEnd());
            MemoryBlock game = mem.getBlock(currentProgram.getAddressFactory().getDefaultAddressSpace().getAddress(0x12000));
            for (MemoryBlock b : mem.getBlocks()) {
                if (b == game || !b.isExecute()) continue;
                for (Function f : fm.getFunctions(b.getStart(), true)) {
                    if (!b.contains(f.getEntryPoint())) break;
                    Map<Long, Integer> callers = new TreeMap<>();
                    for (Reference r : rm.getReferencesTo(f.getEntryPoint())) {
                        if (!r.getReferenceType().isCall() && !r.getReferenceType().isJump()) continue;
                        if (!game.contains(r.getFromAddress())) continue;
                        Function c = fm.getFunctionContaining(r.getFromAddress());
                        long cva = c != null ? c.getEntryPoint().getOffset() : r.getFromAddress().getOffset();
                        callers.merge(cva, 1, Integer::sum);
                    }
                    for (Map.Entry<Long, Integer> e : callers.entrySet())
                        w.printf("%s\t%08x\t%d\t%08x\t%d%n", b.getName(), f.getEntryPoint().getOffset(),
                                 f.getBody().getNumAddresses(), e.getKey(), e.getValue());
                }
            }
        }
    }
}
