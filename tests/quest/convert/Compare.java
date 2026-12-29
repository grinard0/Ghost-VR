// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 theghostonline
// Compare.java ours TOOLS ARG... : converts in this JVM the way ghostvr_jitmap.dll does (GvConvert); prints the jar.
// Compare.java same A.jar B.jar CLASS... : the two jars hold the same classes in one order, each CLASS among them, with the
// same members, and in every method the same calls, field accesses, types, constants, switches, exception types, returns
// and throws in the same order. Local variables, sums and jumps are left out: which slot a value gets differs from run to
// run (two runs of Venture's own way: 111 of 924 classes), and with it an iinc for a load, subtract and store, or a copy.
// Constants and new arrays are compared without their order (an initialiser may fill its arrays in another order), and the
// converter's own hex decoder without the random part of its name.
import java.util.*;
import java.util.zip.*;
import org.objectweb.asm.*;

public final class Compare {
    public static void main(String[] a) throws Exception {
        if (a[0].equals("ours")) {
            System.out.println("JAR " + com.venture.dex.GvConvert.convert(Arrays.copyOfRange(a, 2, a.length), a[1]));
            return;
        }
        LinkedHashMap<String, byte[]> x = read(a[1]), y = read(a[2]);
        if (!new ArrayList<>(x.keySet()).equals(new ArrayList<>(y.keySet()))) { System.out.println("FAIL other classes or another order: " + x.size() + " and " + y.size()); System.exit(1); }
        int differ = 0;
        for (var e : x.entrySet()) if (!code(e.getValue()).equals(code(y.get(e.getKey()))) && differ++ < 5) System.out.println("differs: " + e.getKey());
        boolean all = true;
        for (int i = 3; i < a.length; i++) if (!x.containsKey(a[i])) { all = false; System.out.println("missing: " + a[i]); }
        System.out.println((differ == 0 && all ? "PASS " : "FAIL ") + x.size() + " classes, " + differ + " differ");
        System.exit(differ == 0 && all ? 0 : 1);
    }
    static String code(byte[] bytes) {
        var s = new StringBuilder();
        new ClassReader(bytes).accept(new ClassVisitor(Opcodes.ASM9) {
            @Override public void visit(int v, int a, String n, String g, String p, String[] i) { s.append(a).append(n).append(p).append(Arrays.toString(i)); }
            @Override public FieldVisitor visitField(int a, String n, String d, String g, Object v) { s.append("\nF").append(a).append(n).append(d).append(v); return null; }
            @Override public MethodVisitor visitMethod(int a, String n, String d, String g, String[] t) {
                s.append("\nM").append(a).append(n).append(d).append(Arrays.toString(t));
                return new MethodVisitor(Opcodes.ASM9) {
                    final List<String> loose = new ArrayList<>();
                    void add(Object... parts) { s.append(' '); for (var p : parts) s.append(p).append(','); }
                    @Override public void visitEnd() { Collections.sort(loose); s.append(loose); }
                    @Override public void visitInsn(int o) { if (o >= Opcodes.IRETURN && o <= Opcodes.RETURN || o >= Opcodes.ARRAYLENGTH) add(o); }
                    @Override public void visitTypeInsn(int o, String t) { if (o == Opcodes.ANEWARRAY) loose.add(t); else add(o, t); }
                    @Override public void visitFieldInsn(int o, String w, String n, String d) { add(o, w, n, d); }
                    @Override public void visitMethodInsn(int o, String w, String n, String d, boolean i) { add(o, w, n, d, i); }
                    @Override public void visitInvokeDynamicInsn(String n, String d, Handle h, Object... x) { add("indy", n, d, h, Arrays.toString(x)); }
                    @Override public void visitLdcInsn(Object v) { loose.add(v.getClass().getSimpleName() + v); }
                    @Override public void visitTableSwitchInsn(int lo, int hi, Label l, Label... to) { add("table", lo, hi); }
                    @Override public void visitLookupSwitchInsn(Label l, int[] k, Label[] to) { add("lookup", Arrays.toString(k)); }
                    @Override public void visitMultiANewArrayInsn(String d, int n) { add("multi", d, n); }
                    @Override public void visitTryCatchBlock(Label b, Label e, Label h, String t) { add("try", t); }
                };
            }
        }, ClassReader.SKIP_DEBUG | ClassReader.SKIP_FRAMES);
        return s.toString().replaceAll("d2j.hex.[0-9a-f]+", "d2j-hex");
    }
    static LinkedHashMap<String, byte[]> read(String jar) throws Exception {
        var out = new LinkedHashMap<String, byte[]>();
        try (var in = new ZipInputStream(new java.io.FileInputStream(jar))) {
            for (ZipEntry e; (e = in.getNextEntry()) != null; ) if (e.getName().endsWith(".class")) out.put(e.getName(), in.readAllBytes());
        }
        return out;
    }
}
