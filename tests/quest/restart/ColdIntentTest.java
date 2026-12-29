// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 theghostonline
// A Quest game's 2D panel starting its VR activity in a fresh process, through Venture's own framework jars
// (quest/out/<venture>/venture-framework*.jar) on the Mac's JDK, with a stand-in for the native host.
//
//   panel <manifest dir> <payload file>   the 2D panel's process: start the VR activity as the game does, let the
//                                          main looper deliver it (Venture ends the process there and hands the new
//                                          one a payload), write that payload
//   vr <manifest dir> <payload file>      the restarted process: the intent it starts with
//   guards <manifest dir>                 what still has no way through a restart, and the launcher's own restart
//
// The manifest dir holds the game's compiled AndroidManifest.xml and resources.arsc. vcop2/ is from Virtua Cop 2 VR
// 0.2.15 (github.com/vr4all-standalone/vcop2-vr, GPL), the game of report 773: its SetupActivity.launch()
// (android/app/src/main/java/com/vrlightgunhub/vcop2/SetupActivity.java:149-154) is what "panel" repeats, Meta's
// documented way from a 2D panel into VR (developers.meta.com/horizon/documentation/spatial-sdk/hybrid-apps-overview).
import android.content.ComponentName;
import android.content.Intent;
import android.os.Looper;
import com.venture.runtime.AppMain;
import com.venture.runtime.Host;
import com.venture.runtime.RuntimeEnvironment;
import java.nio.file.Files;
import java.nio.file.Path;
import java.util.Set;

public final class ColdIntentTest {
    static final String PKG = "com.vrlightgunhub.vcop2", VR = PKG + ".GameActivity";
    static final String CAT_VR = "com.oculus.intent.category.VR", CAT_HMD = "org.khronos.openxr.intent.category.IMMERSIVE_HMD";
    static final int COLD = Intent.FLAG_ACTIVITY_NEW_TASK | Intent.FLAG_ACTIVITY_CLEAR_TASK;
    static int fails;

    static void check(boolean ok, String what) {
        System.out.println((ok ? "ok   " : "FAIL ") + what);
        if (!ok) fails++;
    }

    /** The native side: restartProcess ends the process with the payload, as venture-runtime.exe does. */
    static final class StandIn implements Host {
        final Path dir;
        byte[] restart, cold;
        int exitStatus = -1;
        StandIn(Path dir) { this.dir = dir; }
        public int guestTid() { return 1; }
        public void bindClass(Class<?> c) {}
        public void log(int priority, String tag, String message) {}
        public void loadLibrary(String name, ClassLoader loader) {}
        public long createSurface(int width, int height, int format) { return 1; }
        public void releaseSurface(long handle) {}
        public long createNativeActivity(android.app.NativeActivity a, String library, String entry) { return 1; }
        public void nativeActivityEvent(long handle, int event, long surface) {}
        public byte[] readAsset(String path) {
            try { Path p = dir.resolve(path); return Files.isRegularFile(p) ? Files.readAllBytes(p) : null; }
            catch (java.io.IOException e) { throw new IllegalStateException(e); }
        }
        public String[] listAssets(String path) { return new String[0]; }
        public void restartProcess(byte[] payload) { restart = payload.clone(); throw new ThreadDeath(); }
        public void restartProcess() { restart = new byte[0]; throw new ThreadDeath(); }
        public byte[] coldLaunchIntent() { byte[] p = cold; cold = null; return p; }
        public void exitProcess(int status) { exitStatus = status; throw new ThreadDeath(); }
    }

    static StandIn start(Path manifest) throws Exception {
        Path tmp = Files.createTempDirectory("gv-cold-intent-");
        for (String d : new String[] {"data", "data/cache", "obb", "lib"}) Files.createDirectories(tmp.resolve(d));
        String none = tmp.resolve("none.apk").toString();  // no APK file: no classes to load, as a native-only APK
        StandIn host = new StandIn(manifest);
        RuntimeEnvironment.configure(new String[] {PKG, none, tmp.resolve("data").toString(),
            tmp.resolve("data/cache").toString(), tmp.resolve("obb").toString(), tmp.resolve("lib").toString(), "32", none}, host);
        Looper.prepareMainLooper();
        return host;
    }

    /** What src/runtime/core/launch_payload.h activity() reads: the class name after the flags, empty for the launcher. */
    static String nativeActivity(byte[] p) {
        if (p.length < 6) return "";
        int length = (p[4] & 0xff) << 8 | (p[5] & 0xff);
        return p.length - 6 < length ? "" : new String(p, 6, length, java.nio.charset.StandardCharsets.UTF_8);
    }

    static Intent gameIntent() {  // SetupActivity.launch(), Virtua Cop 2 VR 0.2.15
        Intent intent = new Intent(Intent.ACTION_MAIN).setComponent(new ComponentName(PKG, VR));
        intent.addCategory(CAT_VR);
        intent.addCategory(CAT_HMD);
        intent.addFlags(COLD);
        return intent;
    }

    static void panel(Path manifest, Path payload) throws Exception {
        StandIn host = start(manifest);
        AppMain.startActivity(gameIntent());
        String refused = null;
        try {
            Looper.loop();  // Venture's run(): the posted start ends the process (venture.log "Exit caller: ...startActivityForResult")
            check(false, "the main looper ended the process");
        } catch (ThreadDeath ended) {
        } catch (UnsupportedOperationException e) {
            refused = e.getMessage();
        }
        check(refused == null, "the VR activity's start restarts the process"
            + (refused == null ? "" : " (refused: " + refused + ")"));
        check(host.restart != null && host.exitStatus == -1, "the host got a restart, not an exit");
        if (host.restart == null) return;
        check(nativeActivity(host.restart).equals(VR), "the native side reads the VR activity from the payload: "
            + nativeActivity(host.restart));
        Files.write(payload, host.restart);
    }

    static void vr(Path manifest, Path payload) throws Exception {
        StandIn host = start(manifest);
        host.cold = Files.readAllBytes(payload);
        Intent launcher = RuntimeEnvironment.get().packageManager.getLaunchIntentForPackage(PKG);
        Intent intent = AppMain.initialLaunchIntent(launcher, host.coldLaunchIntent(), null);
        check(intent.getComponent().getClassName().equals(VR), "the new process starts " + intent.getComponent().getClassName());
        check(Intent.ACTION_MAIN.equals(intent.getAction()), "with the game's action " + intent.getAction());
        check(Set.of(CAT_VR, CAT_HMD).equals(intent.getCategories()), "and its categories " + intent.getCategories());
        check(intent.getFlags() == Intent.FLAG_ACTIVITY_NEW_TASK, "NEW_TASK kept, CLEAR_TASK spent on the restart");
        var matches = RuntimeEnvironment.get().manifest.resolveActivities(intent, 0);
        check(!matches.isEmpty() && matches.get(0).activityInfo.name.equals(VR), "the manifest resolves it to the VR activity");
        // An activity forwarding its getIntent() (CLEAR_TASK spent) starts in this process, no second restart
        AppMain.startActivity(new Intent(intent));
        check(!AppMain.takePendingRelaunch(), "forwarding that intent doesn't restart again");
    }

    static void refused(Intent intent, String what) {
        AppMain.startActivity(intent);
        try {
            AppMain.takePendingRelaunchPayload();
            check(false, what + " is still refused");
        } catch (UnsupportedOperationException correct) {
            check(true, what + " is still refused");
        }
    }

    static void guards(Path manifest) throws Exception {
        StandIn host = start(manifest);
        Intent launcher = RuntimeEnvironment.get().packageManager.getLaunchIntentForPackage(PKG);
        // data and a type come along now (Venture refused them: no way through)
        AppMain.startActivity(gameIntent().setDataAndType(android.net.Uri.parse("app://private/level?2"), "application/x-level"));
        Intent carried = AppMain.restoreRelaunchIntent(launcher, AppMain.takePendingRelaunchPayload());
        check("app://private/level?2".equals(String.valueOf(carried.getData())) && "application/x-level".equals(carried.getType())
            && carried.getCategories().contains(CAT_VR), "a restart with data and a type keeps them");
        // the launcher with data is no plain launcher: it names its activity, so the data isn't lost to a launcher copy
        AppMain.startActivity(new Intent(launcher).addFlags(COLD).setData(android.net.Uri.parse("app://open")));
        byte[] named = AppMain.takePendingRelaunchPayload();
        check(nativeActivity(named).equals(launcher.getComponent().getClassName())
            && "app://open".equals(String.valueOf(AppMain.restoreRelaunchIntent(launcher, named).getData())),
            "the launcher with data names itself and keeps the data");
        try {
            AppMain.restoreRelaunchIntent(launcher, java.util.Arrays.copyOf(named, named.length - 1));
            check(false, "a cut payload is refused");
        } catch (IllegalStateException correct) {
            check(true, "a cut payload is refused");
        }
        refused(new Intent(Intent.ACTION_MAIN).setComponent(new ComponentName(PKG, PKG + ".NotDeclared")).addFlags(COLD),
            "a restart into an undeclared activity");
        refused(gameIntent().putExtra("number", 1), "a restart with a non-text extra");
        Intent many = gameIntent();
        for (int i = 0; i < 200; i++) many.addCategory("com.test.category.LONG_NAME_" + i);
        refused(many, "a restart past the payload's 4095 bytes");
        // the launcher's own restart (Unreal's): empty activity for the native side, the launcher intent back
        AppMain.startActivity(new Intent(launcher).addFlags(COLD).putExtra("RestartExtra", "-x"));
        byte[] p = AppMain.takePendingRelaunchPayload();
        check(p != null && nativeActivity(p).isEmpty(), "the launcher's restart names no activity");
        Intent back = AppMain.restoreRelaunchIntent(launcher, p);
        check(back.getComponent().equals(launcher.getComponent()) && "-x".equals(back.getStringExtra("RestartExtra"))
            && java.util.Objects.equals(back.getCategories(), launcher.getCategories()), "and comes back as the launcher, extras kept");
        // a declared activity with no categories, as Venture already took it
        AppMain.startActivity(new Intent().setComponent(new ComponentName(PKG, VR)).addFlags(COLD).putExtra("SelectedGame", "vcop2"));
        Intent moved = AppMain.restoreRelaunchIntent(launcher, AppMain.takePendingRelaunchPayload());
        check(moved.getComponent().getClassName().equals(VR) && moved.getAction() == null
            && (moved.getCategories() == null || moved.getCategories().isEmpty())
            && "vcop2".equals(moved.getStringExtra("SelectedGame")), "a plain declared activity still restarts as before");
    }

    public static void main(String[] args) throws Exception {
        Path manifest = Path.of(args[1]);
        switch (args[0]) {
            case "panel" -> panel(manifest, Path.of(args[2]));
            case "vr" -> vr(manifest, Path.of(args[2]));
            case "guards" -> guards(manifest);
            default -> throw new IllegalArgumentException(args[0]);
        }
        System.out.println(fails == 0 ? "PASS " + args[0] : fails + " FAILED " + args[0]);
        System.exit(fails == 0 ? 0 : 1);
    }
}
