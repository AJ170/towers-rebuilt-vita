// Decompile selected functions (by hex address) to a text file.
//   analyzeHeadless <projdir> <project> -process <file> -noanalysis -scriptPath tools/ghidra
//       -postScript DumpFuncs.java <out.c> <addr> [<addr> ...]
//@category lotr-vita
import ghidra.app.script.GhidraScript;
import ghidra.app.decompiler.*;
import ghidra.program.model.address.*;
import ghidra.program.model.listing.*;
import java.io.*;

public class DumpFuncs extends GhidraScript {
    @Override
    public void run() throws Exception {
        String[] a = getScriptArgs();
        DecompInterface di = new DecompInterface();
        di.openProgram(currentProgram);
        AddressSpace sp = currentProgram.getAddressFactory().getDefaultAddressSpace();
        try (PrintWriter w = new PrintWriter(new FileWriter(a[0]))) {
            for (int i = 1; i < a.length; i++) {
                Address at = sp.getAddress(Long.parseLong(a[i], 16));
                Function f = currentProgram.getFunctionManager().getFunctionContaining(at);
                if (f == null) {   // not found by analysis (e.g. only reached via a vtable)
                    disassemble(at);
                    f = createFunction(at, null);
                }
                if (f == null) { w.println("// " + a[i] + ": no function"); continue; }
                DecompileResults r = di.decompileFunction(f, 120, monitor);
                w.println("// " + f.getEntryPoint() + " size=" + f.getBody().getNumAddresses());
                w.println(r.decompileCompleted() ? r.getDecompiledFunction().getC() : "// FAILED");
            }
        }
        di.dispose();
    }
}
