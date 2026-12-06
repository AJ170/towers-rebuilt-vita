// Create functions at the addresses listed in a text file (one hex address per line), e.g.
// the function list of TooTawersRecomp for the Xbox project. Existing functions are kept.
// Usage (headless postScript, not -readOnly): SeedFunctions.java <addresses.txt>
//@category lotr-vita
import java.nio.file.*;
import java.util.*;

import ghidra.app.cmd.disassemble.DisassembleCommand;
import ghidra.app.cmd.function.CreateFunctionCmd;
import ghidra.app.script.GhidraScript;
import ghidra.program.model.address.*;
import ghidra.program.model.listing.*;

public class SeedFunctions extends GhidraScript {
    @Override
    protected void run() throws Exception {
        List<String> lines = Files.readAllLines(Paths.get(getScriptArgs()[0]));
        AddressSpace sp = currentProgram.getAddressFactory().getDefaultAddressSpace();
        FunctionManager fm = currentProgram.getFunctionManager();
        int before = fm.getFunctionCount(), made = 0, failed = 0;
        // pass 1: disassemble every entry so function bodies can follow the code
        for (String l : lines) {
            l = l.trim();
            if (l.isEmpty()) continue;
            Address a = sp.getAddress(Long.parseLong(l, 16));
            if (!currentProgram.getMemory().contains(a)) continue;
            if (getInstructionAt(a) == null) new DisassembleCommand(a, null, true).applyTo(currentProgram, monitor);
        }
        // pass 2: functions (split any function that swallowed a listed entry)
        for (String l : lines) {
            l = l.trim();
            if (l.isEmpty()) continue;
            Address a = sp.getAddress(Long.parseLong(l, 16));
            if (!currentProgram.getMemory().contains(a) || fm.getFunctionAt(a) != null) continue;
            Function host = fm.getFunctionContaining(a);
            if (host != null) {
                // shrink the host so the new entry becomes its own function
                AddressSet body = new AddressSet(host.getBody());
                body.delete(a, host.getBody().getMaxAddress());
                try { host.setBody(body); } catch (Exception e) { /* keep host */ }
            }
            if (new CreateFunctionCmd(a).applyTo(currentProgram, monitor)) made++; else failed++;
        }
        println("functions before " + before + ", created " + made + ", failed " + failed
            + ", now " + fm.getFunctionCount());
    }
}
