//Find functions that reference given addresses (callers / data users), and optionally
//decompile the interesting ones (those with ≤ maxBasicBlocks, excluding import-thunks).
//Usage (headless): -postScript FindRefs.java <addr1> <addr2> ... <outDir> [maxBlocks]
//Writes: <outDir>/RefReport.txt (caller map) + <outDir>/Decomp_<addr>_<name>.c for each
//function that is a DIRECT upward reference holder AND has a real body (not a thunk).
//@category Analysis
import java.io.File;
import java.io.FileWriter;
import java.util.*;

import ghidra.app.decompiler.DecompInterface;
import ghidra.app.decompiler.DecompileResults;
import ghidra.app.script.GhidraScript;
import ghidra.program.model.address.Address;
import ghidra.program.model.address.AddressIterator;
import ghidra.program.model.listing.Function;
import ghidra.program.model.listing.FunctionManager;
import ghidra.program.model.listing.Instruction;
import ghidra.program.model.listing.InstructionIterator;
import ghidra.program.model.listing.Listing;
import ghidra.program.model.symbol.Reference;
import ghidra.program.model.symbol.ReferenceManager;

public class FindRefs extends GhidraScript {

	private DecompInterface decomp;
	private File outDir;
	private int maxBlocks = 400;

	@Override
	public void run() throws Exception {
		String[] args = getScriptArgs();
		java.util.List<Address> targets = new java.util.ArrayList<>();
		File d = null;
		for (String a : args) {
			a = a.trim();
			if (a.isEmpty()) continue;
			if (a.indexOf('/') >= 0 || a.indexOf('\\') >= 0 || a.indexOf(':') >= 0) { d = new File(a); continue; }
			if (a.matches("^[0-9]+$")) { maxBlocks = Integer.parseInt(a); continue; }
			if (a.matches("^[0-9a-fA-F]{4,}$")) targets.add(toAddr(Long.parseLong(a, 16)));
		}
		if (d == null) d = new File("out/ghidra/output");
		outDir = d; outDir.mkdirs();
		if (targets.isEmpty()) { println("NO TARGETS"); return; }

		decomp = new DecompInterface();
		decomp.setSimplificationStyle("decompile");
		if (!decomp.openProgram(currentProgram)) { println("decomp open fail " + decomp.getLastMessage()); return; }

		StringBuilder rep = new StringBuilder();
		ReferenceManager rm = currentProgram.getReferenceManager();
		FunctionManager fm = currentProgram.getFunctionManager();

		for (Address t : targets) {
			rep.append("==== TARGET ").append(t).append(" ====\n");
			Map<String, Address> callers = new TreeMap<>();
			List<Address> upperRefs = new ArrayList<>();
			Iterator<Reference> refIt = rm.getReferencesTo(t);
			while (refIt.hasNext()) {
				Reference r = refIt.next();
				Address from = r.getFromAddress();
				if (from == null) continue;
				Function f = fm.getFunctionContaining(from);
				String fn = (f != null) ? f.getName() : String.format("??@%s", from);
				rep.append(String.format("  ref from %s (%s) type=%s%s\n", from, fn,
						r.getReferenceType(), r.getReferenceType().isCall() ? " CALL" : ""));
				if (r.getReferenceType().isCall() && f != null) {
					callers.put(fn, f.getEntryPoint());
				}
				if (f != null) upperRefs.add(f.getEntryPoint());
			}
			rep.append("  -- direct callers: ").append(callers.size()).append('\n');
			for (Map.Entry<String, Address> e : callers.entrySet()) {
				rep.append("     CALLER ").append(e.getKey()).append(" @ ").append(e.getValue()).append('\n');
			}
			// decompile the direct callers (non-thunk, small enough)
			for (Address a : new LinkedHashSet<>(callers.values())) {
				emit(a, rep);
			}
			println("target " + t + " : " + callers.size() + " callers, see report");
		}

		File repFile = new File(outDir, "RefReport_" + currentProgram.getName() + ".txt");
		try (FileWriter w = new FileWriter(repFile)) { w.write(rep.toString()); }
		println("REPORT written: " + repFile.getAbsolutePath());
	}

	private void emit(Address entry, StringBuilder rep) {
		FunctionManager fm = currentProgram.getFunctionManager();
		Function f = fm.getFunctionAt(entry);
		if (f == null) return;
		if (f.isThunk()) {
			// resolve via thunk target
			Function real = f.getThunkedFunction(true);
			if (real != null) f = real;
		}
		if (f == null) return;
		if (f.getBody().getNumAddresses() > maxBlocks) {
			rep.append("  [skip decompile ").append(f.getName()).append(": too big]\n");
			return;
		}
		DecompileResults res = decomp.decompileFunction(f, 90, monitor);
		StringBuilder sb = new StringBuilder();
		sb.append("// ").append(f.getName()).append(" @ ").append(f.getEntryPoint()).append('\n');
		if (!res.decompileCompleted()) {
			sb.append("// DECOMPILE FAILED: ").append(res.getErrorMessage()).append('\n');
		}
		else {
			sb.append(res.getDecompiledFunction().getC()).append('\n');
		}
		sb.append("//---- raw disasm ----\n");
		InstructionIterator it = currentProgram.getListing().getInstructions(f.getBody(), true);
		int n = 0;
		while (it.hasNext() && n++ < 4000) {
			Instruction i = it.next();
			sb.append(i.getAddressString(false, true)).append("  ").append(i.toString()).append('\n');
		}
		File out = new File(outDir, String.format("Decomp_%s_%s.c", f.getName().replaceAll("[^\\w]", "_"), f.getEntryPoint()));
		try (FileWriter w = new FileWriter(out)) { w.write(sb.toString()); }
		catch (Exception ex) { println("  write fail " + out + " : " + ex); }
		rep.append("  [decompiled ").append(f.getName()).append(" -> ").append(out.getName()).append("]\n");
	}
}