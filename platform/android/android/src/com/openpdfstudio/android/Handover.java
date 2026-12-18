package com.openpdfstudio.android;

import android.app.Activity;
import android.content.ClipData;
import android.content.Context;
import android.content.Intent;
import android.net.Uri;
import android.os.Bundle;
import android.os.CancellationSignal;
import android.os.ParcelFileDescriptor;
import android.print.PageRange;
import android.print.PrintAttributes;
import android.print.PrintAttributes.MediaSize;
import android.print.PrintDocumentAdapter;
import android.print.PrintDocumentInfo;
import android.print.PrintManager;
import android.util.Log;
import android.widget.Toast;

import androidx.core.content.FileProvider;

import java.io.File;
import java.io.FileInputStream;
import java.io.FileOutputStream;
import java.io.IOException;
import java.util.ArrayList;

/** Gives finished files to Android's print service and share sheet. */
public final class Handover {
    private static final double POINT = 72 / 1000.0;  // in the thousandths of an inch Android counts in

    private Handover() {}

    /** The sizes in points, of the first page. Says {@code missing} where Android cannot print. */
    public static void print(Activity activity, String path, String password, String name, int pages,
                             double width, double height, String missing) {
        activity.runOnUiThread(() -> {
            try {
                PrintManager manager = (PrintManager) activity.getSystemService(Context.PRINT_SERVICE);
                manager.print(name, new PdfAdapter(new File(path), password, name, pages),
                        new PrintAttributes.Builder().setMediaSize(paperOf(width, height)).build());
            } catch (RuntimeException e) {  // such as without a print service
                Log.w("Handover", "cannot print", e);
                Toast.makeText(activity, missing, Toast.LENGTH_LONG).show();
            }
        });
    }

    /** Writes the file anew with every page laid on the paper, all sizes in points. */
    private static native boolean fit(String from, String password, String to, double width, double height,
                                      double left, double top, double right, double bottom);

    private static MediaSize paperOf(double width, double height) {
        long across = Math.round(Math.min(width, height) / POINT), down = Math.round(Math.max(width, height) / POINT);
        boolean wide = width > height;
        for (MediaSize size : new MediaSize[] { MediaSize.ISO_A4, MediaSize.NA_LETTER, MediaSize.ISO_A3,
                MediaSize.ISO_A5, MediaSize.ISO_A6, MediaSize.ISO_B5, MediaSize.NA_LEGAL, MediaSize.NA_TABLOID })
            if (Math.abs(size.getWidthMils() - across) < 60 && Math.abs(size.getHeightMils() - down) < 60)
                return wide ? size.asLandscape() : size;
        return wide ? MediaSize.UNKNOWN_LANDSCAPE : MediaSize.UNKNOWN_PORTRAIT;
    }

    public static void share(Activity activity, String[] paths, String type) {
        ArrayList<Uri> uris = new ArrayList<>();
        for (String path : paths)
            uris.add(FileProvider.getUriForFile(
                    activity, activity.getPackageName() + ".qtprovider", new File(path)));
        Intent intent = new Intent(Intent.ACTION_SEND_MULTIPLE);
        intent.setType(type);
        intent.putParcelableArrayListExtra(Intent.EXTRA_STREAM, uris);
        intent.addFlags(Intent.FLAG_GRANT_READ_URI_PERMISSION);
        ClipData clip = ClipData.newRawUri("", uris.get(0));
        for (int i = 1; i < uris.size(); ++i) clip.addItem(new ClipData.Item(uris.get(i)));
        intent.setClipData(clip);
        activity.startActivity(Intent.createChooser(intent, null));
    }

    private static final class PdfAdapter extends PrintDocumentAdapter {
        private final File file;
        private final String password;
        private final String name;
        private final int pages;
        private PrintAttributes wanted;

        PdfAdapter(File file, String password, String name, int pages) {
            this.file = file;
            this.password = password;
            this.name = name;
            this.pages = pages;
        }

        @Override
        public void onLayout(PrintAttributes before, PrintAttributes now, CancellationSignal cancel,
                             LayoutResultCallback callback, Bundle extras) {
            if (cancel.isCanceled()) {
                callback.onLayoutCancelled();
                return;
            }
            wanted = now;
            callback.onLayoutFinished(new PrintDocumentInfo.Builder(name)
                    .setContentType(PrintDocumentInfo.CONTENT_TYPE_DOCUMENT)
                    .setPageCount(pages).build(), !now.equals(before));
        }

        @Override
        public void onWrite(PageRange[] ranges, ParcelFileDescriptor target,
                            CancellationSignal cancel, WriteResultCallback callback) {
            PrintAttributes chosen = wanted;
            // A long document would hold the dialog up.
            new Thread(() -> {
                try {
                    write(chosen, target);
                    if (cancel.isCanceled()) callback.onWriteCancelled();
                    else callback.onWriteFinished(new PageRange[] { PageRange.ALL_PAGES });
                } catch (IOException | RuntimeException e) {
                    Log.w("Handover", "cannot print", e);
                    callback.onWriteFailed(e.getMessage());
                }
            }).start();
        }

        private synchronized void write(PrintAttributes chosen, ParcelFileDescriptor target) throws IOException {
            MediaSize paper = chosen.getMediaSize();
            PrintAttributes.Margins edge = chosen.getMinMargins();
            if (edge == null) edge = PrintAttributes.Margins.NO_MARGINS;
            File fitted = new File(file.getParentFile(), "fitted.pdf");
            if (paper == null || !fit(file.getPath(), password, fitted.getPath(),
                    paper.getWidthMils() * POINT, paper.getHeightMils() * POINT,
                    edge.getLeftMils() * POINT, edge.getTopMils() * POINT,
                    edge.getRightMils() * POINT, edge.getBottomMils() * POINT))
                throw new IOException("cannot lay out " + name);
            try (FileInputStream in = new FileInputStream(fitted);
                 FileOutputStream out = new FileOutputStream(target.getFileDescriptor())) {
                byte[] part = new byte[1 << 16];
                for (int n; (n = in.read(part)) > 0; ) out.write(part, 0, n);
            }
        }
    }
}
