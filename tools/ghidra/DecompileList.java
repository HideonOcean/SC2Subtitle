//Decompile a list of addresses (or their thunks' real targets) to pseudo-C.
//Usage (headless):
//  analyzeHeadless <proj> <name> -process Echelon.dll
//    -scriptPath <this dir> -postScript DecompileList.java \
//    <addr1> <addr2> ... <outDir> [1]
//Or: first argument may be a comma-separated address list.
//OutDir = the argument that contains a '/' or '\' or ':'; "1" anywhere enables
//one-level follow of direct call targets (deduped, thunks resolved).
//@category Analysis
import java.io.File;
import java.io.FileWriter;

import ghidra.app.decompiler.DecompInterface;
import ghidra.app.decompiler.DecompileResults;
import ghidra.app.script.GhidraScript;
import ghidra.program.model.address.Address;
import ghidra.program.model.listing.Function;
import ghidra.program.model.listing.FunctionManager;
import ghidra.program.model.listing.Instruction;
import ghidra.program.model.listing.InstructionIterator;
import ghidra.program.model.listing.Listing;
import ghidra.program.model.symbol.Reference;
import ghidra.program.model.symbol.SourceType;

public class DecompileList extends GhidraScript {

	private java.util.Set<Address> planned = new java.util.LinkedHashSet<>();
	private java.util.Map<Address, String> nameCache = new java.util.LinkedHashMap<>();
	private DecompInterface decomp;
	private File outDir;

	@Override
	public void run() throws Exception {
		String[] args = getScriptArgs();
		boolean follow = false;

		// parse args (robust: comma-list in one arg, or one token per address)
		for (int i = 0; i < args.length; i++) {
			String a = args[i].trim();
			if (a.isEmpty()) continue;
			if (a.equals("1") || a.equalsIgnoreCase("true")) { follow = true; continue; }
			if (a.indexOf('/') >= 0 || a.indexOf('\\') >= 0 || a.indexOf(':') >= 0) {
				outDir = new File(a); continue;
			}
			String[] parts = a.split(",");
			for (String p : parts) {
				p = p.trim();
				if (p.isEmpty()) continue;
				if (p.matches("^[0-9a-fA-F]{4,}$")) {
					planned.add(toAddr(Long.parseLong(p, 16)));
				}
			}
		}
		if (outDir == null) outDir = new File("out/ghidra/output");
		outDir.mkdirs();
		if (planned.isEmpty()) {
			println("NO ADDRESSES PARSED from args: " + java.util.Arrays.toString(args));
			return;
		}
		println("Requested " + planned.size() + " addresses");

		decomp = new DecompInterface();
		decomp.setSimplificationStyle("decompile");
		if (!decomp.openProgram(currentProgram)) {
			println("Decompiler openProgram failed: " + decomp.getLastMessage());
			return;
		}

		if (follow) {
			java.util.Set<Address> extra = new java.util.LinkedHashSet<>();
			for (Address a : planned) {
				Function f = ensureFunction(a);
				if (f != null) collectCallTargets(f, extra);
			}
			planned.addAll(extra);
			println("After following calls: " + planned.size() + " functions");
		}

		for (Address a : planned) {
			try {
				int emit = emitOne(a);
				println((emit > 0 ? "OK   " : "EMPTY ") + a);
			}
			catch (Exception e) {
				println("ERR  " + a + " : " + e);
			}
		}
		println("DONE. Files in " + outDir.getAbsolutePath());
	}

	private Function ensureFunction(Address a) {
		FunctionManager fm = currentProgram.getFunctionManager();
		Function f = fm.getFunctionContaining(a);
		if (f != null) {
			nameCache.put(a, f.getName());
			return f;
		}
		try {
			f = fm.createFunction(null, a, null, SourceType.USER_DEFINED);
			if (f == null) f = fm.getFunctionAt(a);
		}
		catch (Exception e) {
			println("  createFunction(" + a + ") failed: " + e);
		}
		if (f != null) nameCache.put(a, f.getName());
		return f;
	}

	private void collectCallTargets(Function f, java.util.Set<Address> extra) {
		Listing listing = currentProgram.getListing();
		InstructionIterator it = listing.getInstructions(f.getBody(), true);
		while (it.hasNext()) {
			Instruction ins = it.next();
			for (Reference ref : ins.getReferencesFrom()) {
				if (!ref.getReferenceType().isCall()) continue;
				Address d = resolveThunk(ref.getToAddress());
				if (d != null && d.getAddressSpace() != null && !planned.contains(d)) {
					extra.add(d);
					nameCache.put(d, functionName(d));
				}
			}
		}
	}

	/** follow a thunk (single jmp) chain to its real target */
	private Address resolveThunk(Address d) {
		FunctionManager fm = currentProgram.getFunctionManager();
		int hops = 0;
		while (hops++ < 8) {
			Function tf = fm.getFunctionAt(d);
			if (tf != null && tf.isThunk()) {
				Function real = tf.getThunkedFunction(true);
				if (real == null) break;
				d = real.getEntryPoint();
				continue;
			}
			// not a function-manager thunk: check for a 5-byte jmp stub
			Instruction i = currentProgram.getListing().getInstructionAt(d);
			boolean isJmp = (i != null) && hasSingleJumpRef(i);
			if (isJmp) {
				Reference[] rr = i.getReferencesFrom();
				if (rr.length == 1) {
					d = rr[0].getToAddress();
					continue;
				}
			}
			break;
		}
		return d;
	}

	private static boolean hasSingleJumpRef(Instruction i) {
		Reference[] rr = i.getReferencesFrom();
		if (rr.length != 1) return false;
		return rr[0].getReferenceType().isJump() && !rr[0].getReferenceType().isComputed();
	}

	private String functionName(Address a) {
		FunctionManager fm = currentProgram.getFunctionManager();
		Function f = fm.getFunctionAt(a);
		return f != null ? f.getName() : String.format("F_%08X", a.getOffset());
	}

	private int emitOne(Address a) throws Exception {
		Function f = ensureFunction(a);
		if (f == null) {
			println("  no function at " + a);
			return 0;
		}
		String name = nameCache.getOrDefault(a, f.getName());
		DecompileResults res = decomp.decompileFunction(f, 120, monitor);
		StringBuilder sb = new StringBuilder();
		sb.append("// ").append(name).append(" @ ").append(a).append('\n');
		if (!res.decompileCompleted()) {
			String msg = res.getErrorMessage();
			sb.append("// DECOMPILE FAILED: ").append(msg).append('\n');
			println("  decompile failed at " + a + " : " + msg);
		}
		else {
			sb.append(res.getDecompiledFunction().getC()).append('\n');
		}
		sb.append("//---- raw disassembly ----\n");
		Listing listing = currentProgram.getListing();
		InstructionIterator it = listing.getInstructions(f.getBody(), true);
		int n = 0;
		sb.append('\n');
		while (it.hasNext() && n < 4000) {
			Instruction i = it.next();
			sb.append(i.getAddressString(false, true)).append("  ")
			  .append(i.toString()).append('\n');
			n++;
		}
		File out = new File(outDir, name.replaceAll("[^\\w]", "_") + "_" + a.toString() + ".c");
		try (FileWriter w = new FileWriter(out)) {
			w.write(sb.toString());
		}
		return 1;
	}
}