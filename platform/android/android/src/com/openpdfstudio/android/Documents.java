package com.openpdfstudio.android;

import android.app.Activity;
import android.content.Context;
import android.content.Intent;
import android.content.pm.PackageManager;
import android.database.Cursor;
import android.net.Uri;
import android.os.ParcelFileDescriptor;
import android.provider.DocumentsContract;
import android.provider.DocumentsContract.Document;
import android.widget.Toast;

import java.io.IOException;

/** What the app may do with the documents other apps hand it. */
public final class Documents {
    private static final int READ = Intent.FLAG_GRANT_READ_URI_PERMISSION;
    private static final int WRITE = Intent.FLAG_GRANT_WRITE_URI_PERMISSION;

    private Documents() {}

    /** Keeps the access past a restart where it was offered. Qt asks for reading alone. */
    public static void keep(Context context, String uri) {
        for (int access : new int[] { READ | WRITE, READ }) {
            try {
                context.getContentResolver().takePersistableUriPermission(Uri.parse(uri), access);
                return;
            } catch (SecurityException e) {
                // Only lent for now, or only to read.
            }
        }
    }

    public static boolean writable(Context context, String address) {
        Uri uri = Uri.parse(address);
        if (context.checkCallingOrSelfUriPermission(uri, WRITE) == PackageManager.PERMISSION_GRANTED)
            return takesChanges(context, uri);
        // Some apps let anyone write without a grant. This mode leaves the content as it is.
        try (ParcelFileDescriptor file = context.getContentResolver().openFileDescriptor(uri, "rw")) {
            return file != null;
        } catch (IOException | RuntimeException e) {
            return false;
        }
    }

    /** A cloud folder may give a document to write that it keeps read-only itself. */
    private static boolean takesChanges(Context context, Uri uri) {
        if (!DocumentsContract.isDocumentUri(context, uri)) return true;
        try (Cursor found = context.getContentResolver().query(
                uri, new String[] { Document.COLUMN_FLAGS }, null, null, null)) {
            return found == null || !found.moveToFirst() || found.isNull(0)
                    || (found.getInt(0) & Document.FLAG_SUPPORTS_WRITE) != 0;
        } catch (RuntimeException e) {
            return true;
        }
    }

    public static void say(Activity activity, String text) {
        activity.runOnUiThread(() -> Toast.makeText(activity, text, Toast.LENGTH_LONG).show());
    }
}
