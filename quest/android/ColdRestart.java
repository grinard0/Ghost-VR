// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 theghostonline
//
// A game's restart of its own process keeps the whole intent of a declared activity, at build time.
//
//   java -cp <asm.jar>:<classes> ColdRestart IN.jar OUT.jar COLD-CLASSES-DIR
//
// Venture's com.venture.runtime.AppMain refuses a restart whose intent has categories, data or a type (report 773,
// Virtua Cop 2 VR: its 2D panel starts its VR activity the way Meta documents, with the VR categories, and stops on
// "Cold process restart with intent data, categories or an undeclared activity unavailable"). This points three of
// AppMain's methods at com.ghostvr.android.ColdIntent (cold/ColdIntent.java says what it carries), and adds that class:
//   takeRelaunchIntent()           -> ColdIntent.check(pendingRelaunch.getAndSet(null))
//   takePendingRelaunchPayload()   -> ColdIntent.payload(takeRelaunchIntent())
//   restoreRelaunchIntent(i, p)    -> ColdIntent.restore(i, p)
// AppMain's other methods stay Venture's. Venture builds venture-framework.jar and venture-framework-2d.jar with the
// same AppMain, and both get this: the 2D panel's process writes the restart, the VR activity's process reads it.
//
// It stops the build when AppMain isn't the one this was written for: a method or the pendingRelaunch field missing,
// or takeRelaunchIntent without Venture's refusal text (a newer Venture that changed its restart needs a look first).
import java.io.*;
import java.nio.file.*;
import java.util.*;
import java.util.zip.*;
import org.objectweb.asm.*;

public final class ColdRestart implements Opcodes {
    static final String APP = "com/venture/runtime/AppMain", COLD = "com/ghostvr/android/ColdIntent";
    static final String INTENT = "Landroid/content/Intent;", REF = "java/util/concurrent/atomic/AtomicReference";
    static final String REFUSAL = "Cold process restart with intent data, categories or an undeclared activity unavailable";
    static final long EPOCH = 315532800000L;  // 1980-01-01, so the same input gives the same jar (FillAndroid's)
    // name + descriptor -> what it has to be
    static final Map<String, Integer> METHODS = Map.of(
        "takeRelaunchIntent()" + INTENT, ACC_PRIVATE | ACC_STATIC,
        "takePendingRelaunchPayload()[B", ACC_PUBLIC | ACC_STATIC,
        "restoreRelaunchIntent(" + INTENT + "[B)" + INTENT, ACC_PUBLIC | ACC_STATIC);

    public static void main(String[] args) throws Exception {
        Path in = Path.of(args[0]), out = Path.of(args[1]), cold = Path.of(args[2]);
        Map<String, byte[]> added = new TreeMap<>();
        try (var walk = Files.walk(cold)) {
            for (Path p : (Iterable<Path>) walk.filter(f -> f.toString().endsWith(".class"))::iterator)
                added.put(cold.relativize(p).toString().replace(File.separatorChar, '/'), Files.readAllBytes(p));
        }
        if (!added.containsKey(COLD + ".class")) throw new IllegalStateException(cold + " has no " + COLD + ".class");
        boolean patched = false;
        try (ZipFile zip = new ZipFile(in.toFile());
             ZipOutputStream o = new ZipOutputStream(new BufferedOutputStream(Files.newOutputStream(out)))) {
            for (var e : Collections.list(zip.entries())) {
                if (added.containsKey(e.getName())) throw new IllegalStateException(in + " already has " + e.getName());
                byte[] bytes;
                try (var s = zip.getInputStream(e)) { bytes = s.readAllBytes(); }
                if (e.getName().equals(APP + ".class")) { bytes = patch(bytes); patched = true; }
                put(o, e.getName(), bytes);
            }
            for (var a : added.entrySet()) put(o, a.getKey(), a.getValue());
        }
        if (!patched) throw new IllegalStateException(in + " has no " + APP);
        System.out.println("ColdRestart: " + in.getFileName() + ": AppMain's restart keeps the intent ("
            + String.join(", ", added.keySet()) + ")");
    }

    static void put(ZipOutputStream o, String name, byte[] bytes) throws IOException {
        var e = new ZipEntry(name);
        e.setTime(EPOCH);
        o.putNextEntry(e);
        o.write(bytes);
        o.closeEntry();
    }

    static byte[] patch(byte[] original) {
        var reader = new ClassReader(original);
        // what it has: the three methods with their access, the field, and the refusal in takeRelaunchIntent
        Set<String> seen = new HashSet<>();
        boolean[] field = {false}, refusal = {false};
        reader.accept(new ClassVisitor(ASM9) {
            @Override public FieldVisitor visitField(int access, String name, String desc, String sig, Object value) {
                if (name.equals("pendingRelaunch") && desc.equals("L" + REF + ";") && (access & ACC_STATIC) != 0) field[0] = true;
                return null;
            }
            @Override public MethodVisitor visitMethod(int access, String name, String desc, String sig, String[] ex) {
                Integer want = METHODS.get(name + desc);
                if (want == null) return null;
                if ((access & (ACC_PUBLIC | ACC_PRIVATE | ACC_STATIC)) != want)
                    throw new IllegalStateException("AppMain." + name + desc + " has access 0x" + Integer.toHexString(access));
                seen.add(name + desc);
                if (!name.equals("takeRelaunchIntent")) return null;
                return new MethodVisitor(ASM9) {
                    @Override public void visitLdcInsn(Object value) { if (REFUSAL.equals(value)) refusal[0] = true; }
                };
            }
        }, 0);
        if (!seen.equals(METHODS.keySet()) || !field[0] || !refusal[0])
            throw new IllegalStateException("AppMain isn't the one ColdRestart was written for (methods " + seen
                + ", pendingRelaunch " + field[0] + ", refusal text " + refusal[0] + "): look at Venture's restart first");
        var writer = new ClassWriter(reader, 0);
        reader.accept(new ClassVisitor(ASM9, writer) {
            @Override public MethodVisitor visitMethod(int access, String name, String desc, String sig, String[] ex) {
                if (!METHODS.containsKey(name + desc)) return super.visitMethod(access, name, desc, sig, ex);
                MethodVisitor m = super.visitMethod(access, name, desc, sig, ex);
                m.visitCode();
                switch (name) {
                    case "takeRelaunchIntent" -> {
                        m.visitFieldInsn(GETSTATIC, APP, "pendingRelaunch", "L" + REF + ";");
                        m.visitInsn(ACONST_NULL);
                        m.visitMethodInsn(INVOKEVIRTUAL, REF, "getAndSet", "(Ljava/lang/Object;)Ljava/lang/Object;", false);
                        m.visitTypeInsn(CHECKCAST, "android/content/Intent");
                        m.visitMethodInsn(INVOKESTATIC, COLD, "check", "(" + INTENT + ")" + INTENT, false);
                        m.visitInsn(ARETURN);
                        m.visitMaxs(2, 0);
                    }
                    case "takePendingRelaunchPayload" -> {
                        m.visitMethodInsn(INVOKESTATIC, APP, "takeRelaunchIntent", "()" + INTENT, false);
                        m.visitMethodInsn(INVOKESTATIC, COLD, "payload", "(" + INTENT + ")[B", false);
                        m.visitInsn(ARETURN);
                        m.visitMaxs(1, 0);
                    }
                    default -> {  // restoreRelaunchIntent
                        m.visitVarInsn(ALOAD, 0);
                        m.visitVarInsn(ALOAD, 1);
                        m.visitMethodInsn(INVOKESTATIC, COLD, "restore", "(" + INTENT + "[B)" + INTENT, false);
                        m.visitInsn(ARETURN);
                        m.visitMaxs(2, 2);
                    }
                }
                m.visitEnd();
                return null;  // Venture's body is dropped
            }
        }, 0);
        return writer.toByteArray();
    }
}
