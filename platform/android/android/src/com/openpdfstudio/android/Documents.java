package com.openpdfstudio.android;

import android.app.Activity;
import android.content.ClipData;
import android.content.Context;
import android.content.Intent;
import android.content.pm.PackageManager;
import android.database.Cursor;
import android.net.Uri;
import android.os.Build;
import android.os.ParcelFileDescriptor;
import android.provider.DocumentsContract;
import android.provider.DocumentsContract.Document;
import android.provider.MediaStore;
import android.provider.OpenableColumns;
import android.util.Log;
import android.webkit.MimeTypeMap;
import android.widget.Toast;

import androidx.core.content.IntentCompat;

import java.io.FileInputStream;
import java.io.FileOutputStream;
import java.io.IOException;
import java.io.InputStream;
import java.io.OutputStream;
import java.util.Map;
import java.util.concurrent.ConcurrentHashMap;

/** What the app may do with the documents other apps hand it. */
public final class Documents {
    private static final int READ = Intent.FLAG_GRANT_READ_URI_PERMISSION;
    private static final int WRITE = Intent.FLAG_GRANT_WRITE_URI_PERMISSION;

    private static final int PART = 1 << 18;
    private static final String MEDIA = "com.android.providers.media.documents";

    /** Addresses as they came, by what they say. Qt passes them on written another way. */
    private static final Map<String, Uri> given = new ConcurrentHashMap<>();

    private Documents() {}

    /** Notes the documents another app or Android's picker gives. */
    public static void note(Intent intent) {
        if (intent == null) return;
        note(intent.getData());
        ClipData more = intent.getClipData();
        for (int i = 0; more != null && i < more.getItemCount(); i++) note(more.getItemAt(i).getUri());
    }

    private static void note(Uri uri) {
        if (uri != null && "content".equals(uri.getScheme())) given.put(Uri.decode(uri.toString()), uri);
    }

    /** The document behind an address: Android ties every right to its exact text. */
    private static Uri uri(String address) {
        Uri known = given.get(Uri.decode(address));
        return known != null ? known : Uri.parse(address);
    }

    public static String name(Context context, String address) {
        Uri uri = uri(address);
        try (Cursor found = context.getContentResolver().query(
                uri, new String[] { OpenableColumns.DISPLAY_NAME }, null, null, null)) {
            if (found != null && found.moveToFirst() && !found.isNull(0)) return found.getString(0);
        } catch (RuntimeException e) {
            // Then what the address ends with has to do.
        }
        String last = uri.getLastPathSegment();
        return last == null ? "" : last.substring(last.lastIndexOf('/') + 1);
    }

    public static boolean read(Context context, String address, String path) {
        try (InputStream in = context.getContentResolver().openInputStream(uri(address));
                OutputStream out = new FileOutputStream(path)) {
            return in != null && pour(in, out);
        } catch (IOException | RuntimeException e) {
            Log.w("OpenPDF", "cannot read " + e);
            return false;
        }
    }

    public static boolean write(Context context, String path, String address) {
        try (InputStream in = new FileInputStream(path);
                ParcelFileDescriptor to = toWrite(context, uri(address));
                FileOutputStream out = new FileOutputStream(to.getFileDescriptor())) {
            try {
                // Some places keep the end of a longer document, though told to empty it. That breaks a PDF.
                out.getChannel().truncate(0);
            } catch (IOException e) {
                // A cloud folder takes a stream, there is nothing to empty.
            }
            return pour(in, out);
        } catch (IOException | RuntimeException e) {
            Log.w("OpenPDF", "cannot write " + e);
            return false;
        }
    }

    /** Not every app knows every way to open a document for writing. */
    private static ParcelFileDescriptor toWrite(Context context, Uri uri) throws IOException {
        Exception refused = null;
        for (Uri place : new Uri[] { uri, inStore(context, uri) }) {
            for (String mode : new String[] { "wt", "rwt", "w" }) {
                if (place == null) continue;
                try {
                    ParcelFileDescriptor file = context.getContentResolver().openFileDescriptor(place, mode);
                    if (file != null) return file;
                } catch (IOException | RuntimeException e) {
                    if (refused == null) refused = e;
                }
            }
        }
        throw new IOException(refused);
    }

    /** Older Androids give a file from their list of recent ones only to read. Their media store
     *  goes by the same right and takes changes to it. */
    private static Uri inStore(Context context, Uri uri) {
        if (Build.VERSION.SDK_INT < Build.VERSION_CODES.Q || !MEDIA.equals(uri.getAuthority())) return null;
        try {
            return MediaStore.getMediaUri(context, uri);
        } catch (RuntimeException e) {
            return null;
        }
    }

    private static boolean pour(InputStream in, OutputStream out) throws IOException {
        byte[] part = new byte[PART];
        for (int read = in.read(part); read >= 0; read = in.read(part)) out.write(part, 0, read);
        out.flush();
        return true;
    }

    /** Keeps the access past a restart where it was offered. Qt asks for reading alone. */
    public static boolean keep(Context context, String address) {
        for (int access : new int[] { READ | WRITE, READ }) {
            try {
                context.getContentResolver().takePersistableUriPermission(uri(address), access);
                return true;
            } catch (SecurityException e) {
                // Only lent for now, or only to read.
            }
        }
        return false;
    }

    /** A file another app shares, as one it opens: Qt only knows those. */
    public static Intent shared(Intent intent) {
        note(intent);
        if (!Intent.ACTION_SEND.equals(intent.getAction())) return intent;
        Uri file = IntentCompat.getParcelableExtra(intent, Intent.EXTRA_STREAM, Uri.class);
        // Without a file it is only a text or a link.
        if (file == null || !"content".equals(file.getScheme())) return new Intent(Intent.ACTION_MAIN);
        note(file);
        return new Intent(Intent.ACTION_VIEW).setDataAndType(file, intent.getType()).addFlags(intent.getFlags());
    }

    /** The ending a document should have by its kind, where its name has none. */
    public static String ending(Context context, String address) {
        String type = context.getContentResolver().getType(uri(address));
        String ending = type == null ? null : MimeTypeMap.getSingleton().getExtensionFromMimeType(type);
        return ending == null ? "" : ending;
    }

    public static boolean writable(Context context, String address) {
        Uri uri = uri(address);
        if (context.checkCallingOrSelfUriPermission(uri, WRITE) == PackageManager.PERMISSION_GRANTED
                && takesChanges(context, uri))
            return true;
        // A cloud folder may lend a document to write that it keeps read-only itself.
        if (DocumentsContract.isDocumentUri(context, uri) && !MEDIA.equals(uri.getAuthority())) return false;
        // Android's own list of recent files does not say that they can be written, and some
        // apps let anyone write without a grant.
        return opens(context, uri) || opens(context, inStore(context, uri));
    }

    /** This mode leaves the content as it is. */
    private static boolean opens(Context context, Uri uri) {
        if (uri == null) return false;
        try (ParcelFileDescriptor file = context.getContentResolver().openFileDescriptor(uri, "rw")) {
            return file != null;
        } catch (IOException | RuntimeException e) {
            return false;
        }
    }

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

    public static boolean isEmpty(Context context, String address) {
        try (ParcelFileDescriptor file =
                context.getContentResolver().openFileDescriptor(uri(address), "r")) {
            return file != null && file.getStatSize() == 0;
        } catch (IOException | RuntimeException e) {
            return false;
        }
    }

    public static boolean remove(Context context, String address) {
        try {
            return DocumentsContract.deleteDocument(context.getContentResolver(), uri(address));
        } catch (IOException | RuntimeException e) {
            return false;
        }
    }

    public static void say(Activity activity, String text) {
        activity.runOnUiThread(() -> Toast.makeText(activity, text, Toast.LENGTH_LONG).show());
    }
}
