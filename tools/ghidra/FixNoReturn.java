// Undo wrong "non-returning" guesses on the Xbox project, which truncate every caller
// (e.g. 0xb4520, called first by most Lua bindings, cut 388 functions short).
// Truth: the function start list of TooTawersRecomp. If at 3+ call sites the caller's
// recomp span continues after the call, the callee does return.
// Usage (headless postScript, not -readOnly): FixNoReturn.java <recomp_funcs.txt>
//@category lotr-vita
import java.nio.file.*;
import java.util.*;

import ghidra.app.cmd.disassemble.DisassembleCommand;
import ghidra.app.cmd.function.CreateFunctionCmd;
import ghidra.app.script.GhidraScript;
import ghidra.program.model.address.*;
import ghidra.program.model.listing.*;
import ghidra.program.model.symbol.*;

public class FixNoReturn extends GhidraScript {
    @Override
    protected void run() throws Exception {
        TreeSet<Long> starts = new TreeSet<>();
        for (String l : Files.readAllLines(Paths.get(getScriptArgs()[0])))
            if (!l.trim().isEmpty()) starts.add(Long.parseLong(l.trim(), 16));
        FunctionManager fm = currentProgram.getFunctionManager();
        ReferenceManager rm = currentProgram.getReferenceManager();
        Listing listing = currentProgram.getListing();
        Set<Function> fixed = new HashSet<>();
        Set<Function> callers = new HashSet<>();
        for (Function f : fm.getFunctions(true)) {
            if (!f.hasNoReturn()) continue;
            int returnsAfter = 0;
            List<Function> cs = new ArrayList<>();
            for (Reference r : rm.getReferencesTo(f.getEntryPoint())) {
                if (!r.getReferenceType().isCall()) continue;
                Instruction ins = listing.getInstructionAt(r.getFromAddress());
                if (ins == null) continue;
                long after = ins.getMaxAddress().getOffset() + 1;
                Long callerStart = starts.floor(r.getFromAddress().getOffset());
                Long next = starts.higher(r.getFromAddress().getOffset());
                if (callerStart != null && next != null && after < next) returnsAfter++;
                Function c = fm.getFunctionContaining(r.getFromAddress());
                if (c != null) cs.add(c);
            }
            if (returnsAfter >= 3) {
                f.setNoReturn(false);
                fixed.add(f);
                callers.addAll(cs);
            }
        }
        // every call to a function that returns but has lost its fall-through (left over from
        // an earlier no-return guess): restore the fall-through, disassemble after it, and
        // regrow the caller
        int repaired = 0;
        for (Instruction ins : listing.getInstructions(true)) {
            if (!ins.getFlowType().isCall() || ins.getFallThrough() != null) continue;
            Address[] flows = ins.getFlows();
            if (flows.length != 1) continue;
            Function target = fm.getFunctionAt(flows[0]);
            if (target == null || target.hasNoReturn()) continue;
            Long next = starts.higher(ins.getAddress().getOffset());
            long after = ins.getMaxAddress().getOffset() + 1;
            if (next == null || after >= next) continue; // call is the caller's last instruction
            ins.clearFallThroughOverride();
            ins.setFlowOverride(ghidra.program.model.listing.FlowOverride.NONE);
            Address na = ins.getMaxAddress().add(1);
            if (listing.getInstructionAt(na) == null)
                new DisassembleCommand(na, null, true).applyTo(currentProgram, monitor);
            Function c = fm.getFunctionContaining(ins.getAddress());
            if (c != null) callers.add(c);
            repaired++;
        }
        println("call sites repaired: " + repaired);
        int grown = 0;
        for (Function c : callers) {
            long before = c.getBody().getNumAddresses();
            CreateFunctionCmd.fixupFunctionBody(currentProgram, c, monitor);
            if (c.getBody().getNumAddresses() > before) grown++;
        }
        println("non-returning flags cleared: " + fixed.size() + ", callers regrown: " + grown
            + " of " + callers.size());
        for (Function f : fixed) println("  cleared " + f.getEntryPoint() + " " + f.getName());
    }
}
