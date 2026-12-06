// Print the disassembly of an address range (with referenced strings resolved).
//   analyzeHeadless <projdir> <project> -process <file> -noanalysis -scriptPath tools/ghidra
//       -postScript DumpAsm.java <out.txt> <start hex> <end hex> [<start> <end> ...]
//@category lotr-vita
import ghidra.app.script.GhidraScript;
import ghidra.program.model.address.*;
import ghidra.program.model.listing.*;
import ghidra.program.model.symbol.*;
import java.io.*;

public class DumpAsm extends GhidraScript {
    @Override
    public void run() throws Exception {
        String[] a = getScriptArgs();
        AddressSpace sp = currentProgram.getAddressFactory().getDefaultAddressSpace();
        Listing listing = currentProgram.getListing();
        try (PrintWriter w = new PrintWriter(new FileWriter(a[0]))) {
            for (int i = 1; i + 1 < a.length; i += 2) {
                Address lo = sp.getAddress(Long.parseLong(a[i], 16));
                Address hi = sp.getAddress(Long.parseLong(a[i + 1], 16));
                w.println("; ---- " + lo + " .. " + hi);
                for (Instruction ins : listing.getInstructions(new AddressSet(lo, hi), true)) {
                    StringBuilder sb = new StringBuilder();
                    sb.append(ins.getAddress()).append("  ").append(ins.toString());
                    for (Reference r : ins.getReferencesFrom()) {
                        Data d = listing.getDataAt(r.getToAddress());
                        if (d != null && d.hasStringValue()) sb.append("    ; \"").append(d.getValue()).append('"');
                        Symbol s = currentProgram.getSymbolTable().getPrimarySymbol(r.getToAddress());
                        if (s != null && !s.getName().startsWith("DAT_") && d == null) sb.append("    ; ").append(s.getName());
                    }
                    w.println(sb);
                }
            }
        }
    }
}
