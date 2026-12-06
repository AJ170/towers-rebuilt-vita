// Debug labels -> the variables they control -> the functions that use those variables.
// The game registers debug-menu options and statistics counters as (label string, &variable):
// "GRAPHICS/NOAM/Draw Shadows", "Specular Props Drawn", ... For every string matching the
// pattern, each instruction that references it is found; the pointers into .data/.bss used by the
// instructions just before and after it (same call's other arguments) are taken as its variables;
// then every function that references such a variable is listed. Used to name the Xbox drawing
// functions (docs/renderer.md, docs/xbox-render-functions.md).
//   analyzeHeadless <projdir> lotr_xbox -process Default.xbe -noanalysis -readOnly
//       -scriptPath tools/ghidra -postScript VarLabels.java <out.tsv> <word,word,...>   (a label matches if it contains
//       one of the comma-separated words; no regex: Windows' analyzeHeadless.bat mangles "|")
// Output: label \t string_va \t use_site \t variable_va \t function_using_variable \t ref type
//@category lotr-vita
import ghidra.app.script.GhidraScript;
import ghidra.program.model.address.*;
import ghidra.program.model.data.*;
import ghidra.program.model.listing.*;
import ghidra.program.model.mem.*;
import ghidra.program.model.symbol.*;
import java.io.*;
import java.util.*;

public class VarLabels extends GhidraScript {
    @Override
    public void run() throws Exception {
        String[] a = getScriptArgs();
        String[] words = a[1].split(",");
        Listing listing = currentProgram.getListing();
        ReferenceManager rm = currentProgram.getReferenceManager();
        FunctionManager fm = currentProgram.getFunctionManager();
        Memory mem = currentProgram.getMemory();
        MemoryBlock data = mem.getBlock(".data"), bss = mem.getBlock(".data.bss");
        try (PrintWriter w = new PrintWriter(new FileWriter(a[0]))) {
            // labels: printable runs in .rdata / .data (many are not defined as strings in the
            // project), tried at their start and up to 3 bytes in (a run can begin with stray bytes)
            List<Object[]> labels = new ArrayList<>();
            for (MemoryBlock b : mem.getBlocks()) {
                if (!b.isInitialized() || !(b.getName().equals(".rdata") || b.getName().equals(".data"))) continue;
                byte[] buf = new byte[(int) b.getSize()];
                b.getBytes(b.getStart(), buf);
                int i = 0;
                while (i < buf.length) {
                    int j = i;
                    while (j < buf.length && buf[j] >= 0x20 && buf[j] < 0x7f) j++;
                    if (j - i >= 6 && j < buf.length && buf[j] == 0) {
                        String run = new String(buf, i, j - i, "latin1");
                        boolean hit = false;
                        for (String wd : words) if (run.contains(wd)) hit = true;
                        if (hit)
                            for (int k = 0; k < 4 && k < j - i; k++)
                                labels.add(new Object[] { run.substring(k), b.getStart().add(i + k) });
                    }
                    i = j + 1;
                }
            }
            for (Object[] lab : labels) {
                String s = (String) lab[0];
                Address sa = (Address) lab[1];
                // tables in data that hold the label's address: the dwords around it that point
                // into .data / .bss are its variables (e.g. {label, &counter} records)
                {
                    byte[] pat = new byte[] { (byte) sa.getOffset(), (byte) (sa.getOffset() >> 8),
                                              (byte) (sa.getOffset() >> 16), (byte) (sa.getOffset() >> 24) };
                    for (MemoryBlock b : mem.getBlocks()) {
                        if (!b.isInitialized() || !(b.getName().equals(".rdata") || b.getName().equals(".data"))) continue;
                        Address at = b.getStart();
                        while (at != null && at.compareTo(b.getEnd()) < 0) {
                            Address hit = mem.findBytes(at, b.getEnd(), pat, null, true, monitor);
                            if (hit == null) break;
                            if (hit.getOffset() % 4 == 0)
                                for (int k = -16; k <= 16; k += 4) {
                                    if (k == 0) continue;
                                    long v;
                                    try { v = mem.getInt(hit.add(k)) & 0xffffffffL; } catch (Exception e) { continue; }
                                    Address t = sa.getNewAddress(v);
                                    if (!((data != null && data.contains(t)) || (bss != null && bss.contains(t)))) continue;
                                    for (Reference vr : rm.getReferencesTo(t)) {
                                        Function f = fm.getFunctionContaining(vr.getFromAddress());
                                        if (f == null) continue;
                                        w.printf("%s	%s	%s	%s	%s	%s%n", s.replace('	', ' '), sa,
                                                 "table+" + k + "@" + hit, t, f.getEntryPoint(), vr.getReferenceType());
                                    }
                                }
                            at = hit.add(1);
                        }
                    }
                }
                for (Reference r : rm.getReferencesTo(sa)) {
                    Instruction ins = listing.getInstructionAt(r.getFromAddress());
                    if (ins == null) continue;
                    // the neighbouring instructions: 6 before, 6 after
                    List<Instruction> near = new ArrayList<>();
                    Instruction p = ins;
                    for (int k = 0; k < 6 && p != null; k++) { p = p.getPrevious(); if (p != null) near.add(p); }
                    p = ins;
                    for (int k = 0; k < 6 && p != null; k++) { p = p.getNext(); if (p != null) near.add(p); }
                    Set<Address> vars = new LinkedHashSet<>();
                    for (Instruction q : near)
                        for (Reference qr : q.getReferencesFrom()) {
                            Address t = qr.getToAddress();
                            if ((data != null && data.contains(t)) || (bss != null && bss.contains(t))) {
                                Data td = listing.getDataAt(t);
                                if (td != null && td.getValue() instanceof String) continue;
                                vars.add(t);
                            }
                        }
                    for (Address v : vars)
                        for (Reference vr : rm.getReferencesTo(v)) {
                            Function f = fm.getFunctionContaining(vr.getFromAddress());
                            w.printf("%s\t%s\t%s\t%s\t%s\t%s%n", s.replace('\t', ' '), sa,
                                     r.getFromAddress(), v, f != null ? f.getEntryPoint() : vr.getFromAddress(),
                                     vr.getReferenceType());
                        }
                }
            }
        }
    }
}
