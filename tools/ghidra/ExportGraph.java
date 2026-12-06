// Export every function's ordered calls, referenced strings and float/int constants for
// PS2 <-> Xbox function matching (tools/formats/match_funcs.py).
// Usage (headless postScript): ExportGraph.java <out.tsv>
// Line per function: entry \t name \t size \t calls(hex,comma) \t strings(\x1f-separated)
//@category lotr-vita
import java.io.*;
import java.util.*;

import ghidra.app.script.GhidraScript;
import ghidra.program.model.address.*;
import ghidra.program.model.data.StringDataInstance;
import ghidra.program.model.listing.*;
import ghidra.program.model.symbol.*;

public class ExportGraph extends GhidraScript {
    @Override
    protected void run() throws Exception {
        PrintWriter out = new PrintWriter(new FileWriter(getScriptArgs()[0]));
        Listing listing = currentProgram.getListing();
        ReferenceManager rm = currentProgram.getReferenceManager();
        FunctionManager fm = currentProgram.getFunctionManager();
        for (Function f : fm.getFunctions(true)) {
            if (monitor.isCancelled()) break;
            List<String> calls = new ArrayList<>();
            List<String> strs = new ArrayList<>();
            for (Instruction ins : listing.getInstructions(f.getBody(), true)) {
                for (Reference r : rm.getReferencesFrom(ins.getAddress())) {
                    Address to = r.getToAddress();
                    if (r.getReferenceType().isCall()) {
                        Function g = fm.getFunctionAt(to);
                        if (g != null) calls.add(g.getEntryPoint().toString());
                    } else if (r.getReferenceType().isData() || r.getReferenceType().isRead()) {
                        String s = stringAt(to);
                        if (s != null) strs.add(s);
                    }
                }
            }
            out.println(f.getEntryPoint() + "\t" + f.getName() + "\t" + f.getBody().getNumAddresses()
                + "\t" + String.join(",", calls) + "\t" + String.join("\u001f", strs));
        }
        out.close();
    }

    String stringAt(Address a) {
        Data d = getDataAt(a);
        if (d != null && d.hasStringValue()) {
            Object v = d.getValue();
            return v == null ? null : clean(v.toString());
        }
        // undefined bytes: read a printable C string of 4+ chars
        try {
            StringBuilder sb = new StringBuilder();
            for (int i = 0; i < 200; i++) {
                byte b = getByte(a.add(i));
                if (b == 0) break;
                if (b < 32 || b > 126) return null;
                sb.append((char) b);
            }
            return sb.length() >= 4 ? clean(sb.toString()) : null;
        } catch (Exception e) {
            return null;
        }
    }

    static String clean(String s) {
        return s.replace('\t', ' ').replace('\n', ' ').replace('\r', ' ').replace('\u001f', ' ');
    }
}
