package com.openpdfstudio.android;

import android.app.ActivityManager;
import android.app.ApplicationExitInfo;
import android.content.Context;
import android.os.Build;

import java.io.ByteArrayOutputStream;
import java.io.File;
import java.io.IOException;
import java.io.InputStream;
import java.io.PrintWriter;
import java.nio.charset.StandardCharsets;
import java.nio.file.Files;

/** How the app last ended in front of the user, as Android wrote it down. */
public final class LastExit {
    private LastExit() {}

    private static File note(Context context) {
        return new File(context.getFilesDir(), "exception.txt");
    }

    /** Android's record leaves out the stack of a Java exception, so it is kept here. */
    public static void watch(Context context) {
        File note = note(context);
        Thread.UncaughtExceptionHandler before = Thread.getDefaultUncaughtExceptionHandler();
        Thread.setDefaultUncaughtExceptionHandler((thread, error) -> {
            try (PrintWriter out = new PrintWriter(note, "UTF-8")) {
                error.printStackTrace(out);
            } catch (IOException e) {
                // The crash goes on without it.
            }
            if (before != null) before.uncaughtException(thread, error);
        });
    }

    private static ApplicationExitInfo find(Context context) {
        ActivityManager manager = context.getSystemService(ActivityManager.class);
        for (ApplicationExitInfo exit : manager.getHistoricalProcessExitReasons(null, 0, 16)) {
            switch (exit.getReason()) {
            case ApplicationExitInfo.REASON_CRASH:
            case ApplicationExitInfo.REASON_CRASH_NATIVE:
            case ApplicationExitInfo.REASON_ANR:
            case ApplicationExitInfo.REASON_DEPENDENCY_DIED:
            case ApplicationExitInfo.REASON_EXCESSIVE_RESOURCE_USAGE:
                return exit;
            case ApplicationExitInfo.REASON_LOW_MEMORY:
            case ApplicationExitInfo.REASON_SIGNALED:
                if (exit.getImportance() <= ActivityManager.RunningAppProcessInfo.IMPORTANCE_FOREGROUND) return exit;
                break;
            default:
                break;
            }
        }
        return null;
    }

    /** "reason|time|memory in KB|words", empty when there is nothing to tell. */
    public static String reason(Context context) {
        if (Build.VERSION.SDK_INT < 30) return note(context).exists() ? "4|" + note(context).lastModified() + "|0|" : "";
        ApplicationExitInfo exit = find(context);
        return exit == null ? "" : exit.getReason() + "|" + exit.getTimestamp() + "|" + exit.getPss() + "|"
                + exit.getDescription();
    }

    /** The stack: text, or Android's binary form after a crash in native code. */
    public static byte[] trace(Context context) {
        try {
            ApplicationExitInfo exit = Build.VERSION.SDK_INT < 30 ? null : find(context);
            if (exit == null || exit.getReason() == ApplicationExitInfo.REASON_CRASH)
                return Files.readAllBytes(note(context).toPath());
            InputStream in = exit.getTraceInputStream();
            if (in == null) return new byte[0];
            ByteArrayOutputStream out = new ByteArrayOutputStream();
            byte[] part = new byte[1 << 16];
            for (int n = in.read(part); n > 0 && out.size() < 1 << 23; n = in.read(part)) out.write(part, 0, n);
            in.close();
            return out.toByteArray();
        } catch (IOException | RuntimeException e) {
            return e.toString().getBytes(StandardCharsets.UTF_8);
        }
    }
}
