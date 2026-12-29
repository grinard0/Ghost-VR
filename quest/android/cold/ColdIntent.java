// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 theghostonline
// Based on Venture's com.venture.runtime.AppMain (github.com/Villagers654/Venture, GPL-3.0, the same at v0.3.2.4 and v0.3.3)
//
// A game's restart of its own process, with the whole intent of a declared activity carried across.
//
// When a game starts an activity with NEW_TASK | CLEAR_TASK, Venture ends the process and starts a fresh one with that
// intent (Android runs a new task, often in its own process). Venture carries the flags, the activity, the action and
// text extras, and refuses everything else: "Cold process restart with intent data, categories or an undeclared
// activity unavailable", and the game stops. Meta's documented way from a 2D panel into VR names the VR categories
// (developers.meta.com/horizon/documentation/spatial-sdk/hybrid-apps-overview), so a hybrid game stopped right after its
// panel: Virtua Cop 2 VR (report 773, venture.log "Exit caller: ...AppMain.lambda$startActivityForResult$3" then that
// line), whose SetupActivity.launch() starts GameActivity with ACTION_MAIN, com.oculus.intent.category.VR and
// org.khronos.openxr.intent.category.IMMERSIVE_HMD.
//
// Here the categories, the data and the type ride along after Venture's extras. Only Java reads that part: the native
// side (src/runtime/core/launch_payload.h) reads the activity's name, to pick the 2D or VR framework, and that stays
// where it was. An undeclared activity, extras other than text, and an intent past the payload's 4095 bytes are still
// refused, as Venture does. Android itself resolves an explicit intent by its component alone, and Venture's
// PackageModel.resolveActivities does the same, so the categories don't change which activity starts; the game's
// activity gets them back in getIntent().
//
// quest/android/ColdRestart.java points AppMain's takeRelaunchIntent, takePendingRelaunchPayload and
// restoreRelaunchIntent here, in venture-framework.jar and venture-framework-2d.jar (the panel's process writes the
// payload, the VR activity's process reads it). Test: tests/quest/restart.
package com.ghostvr.android;

import android.content.ComponentName;
import android.content.Intent;
import android.net.Uri;
import com.venture.runtime.RuntimeEnvironment;
import java.io.ByteArrayInputStream;
import java.io.ByteArrayOutputStream;
import java.io.DataInputStream;
import java.io.DataOutputStream;
import java.io.IOException;
import java.util.Objects;
import java.util.Set;

public final class ColdIntent {
    private ColdIntent() {}

    private static Intent launcher() {
        var env = RuntimeEnvironment.get();
        return env.packageManager.getLaunchIntentForPackage(env.manifest.info.packageName);
    }

    /** The launch activity as the launcher starts it, with nothing more: the restart names no activity then. */
    private static boolean plainLauncher(Intent intent) {
        var launcher = launcher();
        return launcher != null && launcher.getComponent().equals(intent.getComponent())
            && Objects.equals(launcher.getAction(), intent.getAction())
            && Objects.equals(launcher.getCategories(), intent.getCategories())
            && intent.getData() == null && intent.getType() == null;
    }

    private static boolean declared(Intent intent) {
        if (intent.getComponent() == null) return false;
        String name = intent.getComponent().getClassName();
        for (var activity : RuntimeEnvironment.get().manifest.activities)
            if (activity.name.equals(name)) return true;
        return false;
    }

    /** AppMain.takeRelaunchIntent: the pending intent, or null; refused when its activity has no way through. */
    public static Intent check(Intent intent) {
        if (intent == null) return null;
        if (!plainLauncher(intent) && !declared(intent))
            throw new UnsupportedOperationException("Cold process restart into an undeclared activity unavailable");
        return intent;
    }

    /** AppMain.takePendingRelaunchPayload's encoding: Venture's, then the categories, the data and the type. */
    public static byte[] payload(Intent intent) {
        if (intent == null) return null;
        try {
            var bytes = new ByteArrayOutputStream();
            var output = new DataOutputStream(bytes);
            output.writeInt(intent.getFlags());
            boolean launcher = plainLauncher(intent);
            output.writeUTF(launcher ? "" : intent.getComponent().getClassName());
            output.writeUTF(launcher || intent.getAction() == null ? "" : intent.getAction());
            var extras = intent.getExtras();
            if (extras == null) extras = android.os.Bundle.EMPTY;
            output.writeInt(extras.size());
            for (var key : extras.keySet()) {
                var value = extras.get(key);
                if (key == null || (value != null && !(value instanceof String)))
                    throw new UnsupportedOperationException("Cold intent supports only named string extras");
                output.writeUTF(key);
                output.writeBoolean(value != null);
                if (value != null) output.writeUTF((String) value);
            }
            Set<String> categories = launcher ? null : intent.getCategories();
            output.writeInt(categories == null ? 0 : categories.size());
            if (categories != null) for (var category : categories) output.writeUTF(category);
            Uri data = launcher ? null : intent.getData();
            String type = launcher ? null : intent.getType();
            output.writeBoolean(data != null);
            if (data != null) output.writeUTF(data.toString());
            output.writeBoolean(type != null);
            if (type != null) output.writeUTF(type);
            if (bytes.size() > 4095) throw new UnsupportedOperationException("Cold intent exceeds transport capacity");
            return bytes.toByteArray();
        } catch (IOException failure) {
            throw new IllegalStateException("Cannot encode cold launch intent");
        }
    }

    /** AppMain.restoreRelaunchIntent: the fresh process's intent from that payload. */
    public static Intent restore(Intent launcher, byte[] payload) {
        if (payload == null || payload.length == 0) return launcher;
        try {
            if (payload.length > 4095) throw new IOException();
            var input = new DataInputStream(new ByteArrayInputStream(payload));
            // The fresh process is the cleared task, so the restart spent CLEAR_TASK. Keeping it would make an activity
            // that forwards getIntent() restart the process again (Venture's own comment).
            int flags = input.readInt() & ~Intent.FLAG_ACTIVITY_CLEAR_TASK;
            String activity = input.readUTF(), action = input.readUTF();
            var intent = activity.isEmpty() ? new Intent(launcher)
                : new Intent(action.isEmpty() ? null : action).setComponent(
                      new ComponentName(launcher.getComponent().getPackageName(), activity));
            intent.setFlags(flags);
            int count = input.readInt();
            if (count < 0 || count > payload.length / 3) throw new IOException();
            for (int i = 0; i < count; ++i) {
                String key = input.readUTF();
                intent.putExtra(key, input.readBoolean() ? input.readUTF() : null);
            }
            int categories = input.readInt();
            if (categories < 0 || categories > payload.length / 2) throw new IOException();
            for (int i = 0; i < categories; ++i) intent.addCategory(input.readUTF());
            String data = input.readBoolean() ? input.readUTF() : null;
            String type = input.readBoolean() ? input.readUTF() : null;
            if (data != null || type != null) intent.setDataAndType(data == null ? null : Uri.parse(data), type);
            if (input.available() != 0) throw new IOException();
            return intent;
        } catch (IOException failure) {
            throw new IllegalStateException("Invalid cold launch intent");
        }
    }
}
