// Decompile functions whose extent Ghidra got wrong: each argument is <start>:<end> (hex, end
// exclusive). Functions starting inside the range are removed first and the one at <start> is
// given the whole range as its body (in memory only: run with -readOnly, nothing is saved).
//   analyzeHeadless <projdir> <project> -process <file> -readOnly -noanalysis -scriptPath tools/ghidra
//       -postScript DumpRange.java <out.c> <start>:<end> [...]
//@category lotr-vita
import ghidra.app.script.GhidraScript;
import ghidra.app.decompiler.*;
import ghidra.program.model.address.*;
import ghidra.program.model.listing.*;
import ghidra.program.model.symbol.SourceType;
import java.io.*;
import java.util.*;

public class DumpRange extends GhidraScript {
    @Override
    public void run() throws Exception {
        String[] a = getScriptArgs();
        AddressSpace sp = currentProgram.getAddressFactory().getDefaultAddressSpace();
        FunctionManager fm = currentProgram.getFunctionManager();
        List<Function> todo = new ArrayList<>();
        List<String> names = new ArrayList<>();
        for (int i = 1; i < a.length; i++) {
            String[] p = a[i].split(":");
            Address s = sp.getAddress(Long.parseLong(p[0], 16));
            Address e = sp.getAddress(Long.parseLong(p[1], 16) - 1);
            AddressSet body = new AddressSet(s, e);
            List<Function> inner = new ArrayList<>();
            for (Function f : fm.getFunctions(body, true)) if (!f.getEntryPoint().equals(s)) inner.add(f);
            for (Function f : inner) fm.removeFunction(f.getEntryPoint());
            disassemble(s);
            Function f = fm.getFunctionAt(s);
            if (f == null) {
                Function c = fm.getFunctionContaining(s);
                if (c != null) fm.removeFunction(c.getEntryPoint());
                f = fm.createFunction(null, s, body, SourceType.USER_DEFINED);
            } else {
                f.setBody(body);
            }
            todo.add(f);
            names.add(a[i]);
        }
        DecompInterface di = new DecompInterface();
        di.openProgram(currentProgram);
        try (PrintWriter w = new PrintWriter(new FileWriter(a[0]))) {
            for (int i = 0; i < todo.size(); i++) {
                Function f = todo.get(i);
                if (f == null) { w.println("// " + names.get(i) + ": no function"); continue; }
                DecompileResults r = di.decompileFunction(f, 300, monitor);
                w.println("// " + names.get(i) + " size=" + f.getBody().getNumAddresses());
                w.println(r.decompileCompleted() ? r.getDecompiledFunction().getC() : "// FAILED " + r.getErrorMessage());
            }
        }
        di.dispose();
    }
}
