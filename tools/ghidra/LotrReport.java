// Quality report for an imported program + decompile selected functions.
// Usage (headless postScript): LotrReport.java <out_dir> [name-substring ...]
// Writes <out_dir>/report.txt and <out_dir>/sample.c.
//@category lotr-vita
import java.io.*;
import java.util.*;

import ghidra.app.decompiler.*;
import ghidra.app.script.GhidraScript;
import ghidra.program.model.listing.*;
import ghidra.program.model.address.*;

public class LotrReport extends GhidraScript {
    @Override
    protected void run() throws Exception {
        String[] args = getScriptArgs();
        File outDir = new File(args.length > 0 ? args[0] : ".");
        outDir.mkdirs();
        Listing listing = currentProgram.getListing();
        FunctionManager fm = currentProgram.getFunctionManager();

        int nFunc = fm.getFunctionCount();
        // undecodable bytes inside the code block
        long badBytes = 0;
        int badRuns = 0;
        for (MemoryBlockWrapper b : blocks()) {
            AddressSetView undef = listing.getUndefinedRanges(
                new AddressSet(b.start, b.end), false, monitor);
            for (AddressRange r : undef) {
                if (fm.getFunctionContaining(r.getMinAddress()) != null) {
                    badBytes += r.getLength();
                    badRuns++;
                }
            }
        }
        int bookmarksErr = currentProgram.getBookmarkManager().getBookmarkCount("Error");

        // decompile everything with a short timeout, count failures
        DecompInterface di = new DecompInterface();
        di.openProgram(currentProgram);
        int ok = 0, fail = 0, n = 0;
        List<String> failed = new ArrayList<>();
        PrintWriter sample = new PrintWriter(new FileWriter(new File(outDir, "sample.c")));
        Set<String> wanted = new HashSet<>();
        for (int i = 1; i < args.length; i++) wanted.add(args[i]);
        for (Function f : fm.getFunctions(true)) {
            if (monitor.isCancelled()) break;
            n++;
            DecompileResults r = di.decompileFunction(f, 30, monitor);
            boolean good = r != null && r.decompileCompleted() && r.getDecompiledFunction() != null;
            if (good) ok++; else { fail++; if (failed.size() < 50) failed.add(f.getEntryPoint() + " " + f.getName()); }
            for (String w : wanted) {
                if (f.getName().contains(w) && good) {
                    sample.println("// " + f.getEntryPoint() + " " + f.getName(true));
                    sample.println(r.getDecompiledFunction().getC());
                }
            }
        }
        sample.close();
        di.dispose();

        PrintWriter rep = new PrintWriter(new FileWriter(new File(outDir, "report.txt")));
        rep.println("program            " + currentProgram.getName() + " (" + currentProgram.getLanguageID() + ")");
        rep.println("functions          " + nFunc);
        rep.println("decompiled ok      " + ok);
        rep.println("decompile failed   " + fail);
        rep.println("undefined runs in functions " + badRuns + " (" + badBytes + " bytes)");
        rep.println("error bookmarks    " + bookmarksErr);
        for (String s : failed) rep.println("  failed: " + s);
        rep.close();
        println("report written to " + outDir);
    }

    static class MemoryBlockWrapper { Address start, end; }

    List<MemoryBlockWrapper> blocks() {
        List<MemoryBlockWrapper> out = new ArrayList<>();
        for (ghidra.program.model.mem.MemoryBlock b : currentProgram.getMemory().getBlocks()) {
            if (!b.isExecute() || !b.isInitialized()) continue;
            MemoryBlockWrapper w = new MemoryBlockWrapper();
            w.start = b.getStart(); w.end = b.getEnd();
            out.add(w);
        }
        return out;
    }
}
