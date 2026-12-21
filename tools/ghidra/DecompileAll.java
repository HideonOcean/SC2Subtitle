//Decompile every function of the current program into <outDir>/<addr>_<name>.c
//Usage (headless):
//  analyzeHeadless <proj> <name> -process <dll> -scriptPath <this dir> \
//    -postScript DecompileAll.java <outDir>
//@category Analysis
import java.io.File;
import java.io.FileWriter;
import java.util.ArrayList;
import java.util.List;

import ghidra.app.decompiler.DecompInterface;
import ghidra.app.decompiler.DecompileResults;
import ghidra.app.script.GhidraScript;
import ghidra.program.model.listing.Function;
import ghidra.program.model.listing.FunctionIterator;

public class DecompileAll extends GhidraScript {

    @Override
    public void run() throws Exception {
        String[] args = getScriptArgs();
        if (args.length < 1) {
            println("DecompileAll: need outDir");
            return;
        }
        File outDir = new File(args[0]);
        if (!outDir.exists() && !outDir.mkdirs()) {
            println("cannot create " + outDir);
            return;
        }

        DecompInterface decomp = new DecompInterface();
        decomp.openProgram(currentProgram);

        int n = 0, ok = 0;
        FunctionIterator it = currentProgram.getFunctionManager().getFunctions(true);
        List<Function> funcs = new ArrayList<>();
        while (it.hasNext()) funcs.add(it.next());
        println("functions: " + funcs.size());

        for (Function f : funcs) {
            ++n;
            String name = f.getName().replaceAll("[^A-Za-z0-9_.-]", "_");
            String fn = String.format("%08x_%s.c", f.getEntryPoint().getOffset(), name);
            File o = new File(outDir, fn);
            try {
                DecompileResults r = decomp.decompileFunction(f, 60, monitor);
                if (r != null && r.decompileCompleted() && r.getDecompiledFunction() != null) {
                    try (FileWriter w = new FileWriter(o)) {
                        w.write("// " + f.getName() + " @ " + f.getEntryPoint() + "\n");
                        w.write(r.getDecompiledFunction().getC());
                    }
                    ++ok;
                }
            } catch (Exception e) {
                // skip
            }
        }
        println("decompiled " + ok + "/" + n + " -> " + outDir);
    }
}
