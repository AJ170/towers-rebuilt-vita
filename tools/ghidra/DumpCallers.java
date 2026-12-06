// Decompile the functions that call (or read / write) the given addresses - functions or data -
// plus the functions containing them, to a text file (read-only).
//   analyzeHeadless <projdir> <project> -process <file> -noanalysis -readOnly -scriptPath tools/ghidra
//       -postScript DumpCallers.java <out.c> <addr> [<addr> ...]
//@category lotr-vita
import ghidra.app.script.GhidraScript;
import ghidra.app.decompiler.*;
import ghidra.program.model.address.*;
import ghidra.program.model.listing.*;
import ghidra.program.model.symbol.*;
import java.io.*;
import java.util.*;

public class DumpCallers extends GhidraScript {
    @Override
    public void run() throws Exception {
        String[] a = getScriptArgs();
        DecompInterface di = new DecompInterface();
        di.openProgram(currentProgram);
        AddressSpace sp = currentProgram.getAddressFactory().getDefaultAddressSpace();
        FunctionManager fm = currentProgram.getFunctionManager();
        Set<Function> todo = new LinkedHashSet<>();
        try (PrintWriter w = new PrintWriter(new FileWriter(a[0]))) {
            for (int i = 1; i < a.length; i++) {
                Address at = sp.getAddress(Long.parseLong(a[i], 16));
                Function f = fm.getFunctionContaining(at);
                Address target = at;
                if (f != null) { todo.add(f); target = f.getEntryPoint(); }
                for (Reference r : getReferencesTo(target)) {
                    Function c = fm.getFunctionContaining(r.getFromAddress());
                    w.println("// " + target + " <- " + r.getFromAddress() + " " + r.getReferenceType() + " in " + (c == null ? "?" : c.getEntryPoint()));
                    if (c != null) todo.add(c);
                }
            }
            for (Function f : todo) {
                DecompileResults r = di.decompileFunction(f, 120, monitor);
                w.println("// " + f.getEntryPoint() + " size=" + f.getBody().getNumAddresses());
                w.println(r.decompileCompleted() ? r.getDecompiledFunction().getC() : "// FAILED");
            }
        }
        di.dispose();
    }
}
