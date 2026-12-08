// Headless Ghidra decompiler for Classic S5L8702 firmware images.
// Maps IRAM0 (first 0xAE48 bytes of the image copied to 0x22000000), optional
// Reprise CFW tail (bytes from 0x00A23D00 copied to 0x08B3C000), then runs
// targeted ARM disassembly, function creation, and DecompInterface C output
// for requested addresses passed as script arguments.
// @category Classic

import ghidra.app.cmd.disassemble.DisassembleCommand;
import ghidra.app.cmd.function.CreateFunctionCmd;
import ghidra.app.decompiler.DecompInterface;
import ghidra.app.decompiler.DecompileOptions;
import ghidra.app.decompiler.DecompileResults;
import ghidra.app.script.GhidraScript;
import ghidra.program.model.address.Address;
import ghidra.program.model.address.AddressSet;
import ghidra.program.model.listing.Function;
import ghidra.program.model.listing.Instruction;
import ghidra.program.model.listing.InstructionIterator;
import ghidra.program.model.mem.Memory;
import ghidra.program.model.mem.MemoryBlock;
import java.io.FileWriter;
import java.io.PrintWriter;
import java.nio.file.Files;
import java.nio.file.Paths;

public class ClassicDecompile extends GhidraScript {

    private static final long DRAM_BASE = 0x08000000L;
    private static final long IRAM_BASE = 0x22000000L;
    private static final int IRAM_COPY_LEN = 0xAE48;
    private static final long CFW_BASE = 0x08B3C000L;
    private static final int CFW_FILE_OFF = 0x00A23D00;

    private void ensureBlock(String name, long addr, byte[] bytes) throws Exception {
        Memory mem = currentProgram.getMemory();
        Address start = toAddr(addr);
        if (mem.getBlock(start) != null) {
            return;
        }
        MemoryBlock blk = mem.createInitializedBlock(name, start, bytes.length, (byte) 0, monitor, false);
        blk.setRead(true);
        blk.setWrite(true);
        blk.setExecute(true);
        mem.setBytes(start, bytes);
    }

    private void mapRuntimeSegments(String rawPath) throws Exception {
        byte[] raw = Files.readAllBytes(Paths.get(rawPath));
        int iramLen = Math.min(IRAM_COPY_LEN, raw.length);
        byte[] iram = new byte[0x40000];
        System.arraycopy(raw, 0, iram, 0, iramLen);
        ensureBlock("IRAM", IRAM_BASE, iram);

        // Zero-initialized MMIO/data tail helper for decompiler constant/type resolution,
        // plus Reprise CFW relocation when present beyond base OSOS size.
        if (raw.length > CFW_FILE_OFF) {
            byte[] cfw = new byte[0xF0000];
            int tailLen = Math.min(raw.length - CFW_FILE_OFF, cfw.length);
            System.arraycopy(raw, CFW_FILE_OFF, cfw, 0, tailLen);
            ensureBlock("CFW_PAYLOAD", CFW_BASE, cfw);
        }
        // Zero-fill BSS gap 0x08A23D00..0x08B3C000 so strings/refs resolve cleanly.
        Memory mem = currentProgram.getMemory();
        if (mem.getBlock(toAddr(DRAM_BASE + CFW_FILE_OFF)) == null) {
            int bssLen = (int) (CFW_BASE - (DRAM_BASE + CFW_FILE_OFF));
            if (bssLen > 0) {
                MemoryBlock bss = mem.createUninitializedBlock("OSOS_BSS", toAddr(DRAM_BASE + CFW_FILE_OFF), bssLen, false);
                bss.setRead(true);
                bss.setWrite(true);
            }
        }
    }

    @Override
    protected void run() throws Exception {
        String[] args = getScriptArgs();
        if (args.length < 3) {
            printerr("usage: ClassicDecompile <raw_body_path> <out_txt_path> <addr_hex>...");
            return;
        }
        String rawPath = args[0];
        String outPath = args[1];
        mapRuntimeSegments(rawPath);

        DecompInterface ifc = new DecompInterface();
        DecompileOptions opts = new DecompileOptions();
        ifc.setOptions(opts);
        if (!ifc.openProgram(currentProgram)) {
            printerr("DecompInterface.openProgram failed: " + ifc.getLastMessage());
            return;
        }

        try (PrintWriter out = new PrintWriter(new FileWriter(outPath))) {
            out.printf("// Program: %s (%s)\n", rawPath, currentProgram.getLanguageID());
            for (int i = 2; i < args.length; i++) {
                String spec = args[i];
                String[] parts = spec.split(":", 2);
                long addrVal = Long.decode(parts[0]);
                String label = parts.length > 1 ? parts[1] : String.format("fn_%08x", addrVal);
                Address addr = toAddr(addrVal);

                out.printf("\n/* === %s @ 0x%08x === */\n", label, addrVal);
                if (currentProgram.getMemory().getBlock(addr) == null) {
                    out.println("// UNMAPPED ADDRESS");
                    continue;
                }

                DisassembleCommand disCmd = new DisassembleCommand(addr, null, true);
                disCmd.applyTo(currentProgram, monitor);

                Function fn = getFunctionAt(addr);
                if (fn == null) {
                    Function containing = getFunctionContaining(addr);
                    if (containing != null && !containing.getEntryPoint().equals(addr)) {
                        out.printf("// inside function %s @ 0x%08x\n",
                                containing.getName(), containing.getEntryPoint().getOffset());
                        fn = containing;
                    } else {
                        CreateFunctionCmd fnCmd = new CreateFunctionCmd(label, addr, null, ghidra.program.model.symbol.SourceType.USER_DEFINED);
                        fnCmd.applyTo(currentProgram, monitor);
                        fn = getFunctionAt(addr);
                    }
                }

                if (fn == null) {
                    out.println("// Failed to create/find function; first 24 instructions:");
                    AddressSet span = new AddressSet(addr, addr.add(96));
                    InstructionIterator it = currentProgram.getListing().getInstructions(span, true);
                    int n = 0;
                    while (it.hasNext() && n++ < 24) {
                        Instruction insn = it.next();
                        out.printf("//   0x%08x: %s\n", insn.getAddress().getOffset(), insn.toString());
                    }
                    continue;
                }

                DecompileResults res = ifc.decompileFunction(fn, 30, monitor);
                if (res != null && res.decompileCompleted() && res.getDecompiledFunction() != null) {
                    out.println(res.getDecompiledFunction().getC());
                } else {
                    out.printf("// Decompilation failed: %s\n", res == null ? "null" : res.getErrorMessage());
                }
            }
        } finally {
            ifc.dispose();
        }
    }
}
