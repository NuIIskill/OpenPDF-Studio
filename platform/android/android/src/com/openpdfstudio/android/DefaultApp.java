package com.openpdfstudio.android;

import android.app.Activity;
import android.content.ActivityNotFoundException;
import android.content.ComponentName;
import android.content.Context;
import android.content.Intent;
import android.content.pm.PackageManager;
import android.content.pm.ResolveInfo;
import android.net.Uri;
import android.os.Build;

import androidx.core.content.FileProvider;

import java.io.File;

/** Which app Android opens PDFs with. Only the user can decide that, in Android's own window. */
public final class DefaultApp {
    private DefaultApp() {}

    private static String authority(Context context) {
        return context.getPackageName() + ".qtprovider";
    }

    private static Intent view(Uri uri) {
        return new Intent(Intent.ACTION_VIEW).setDataAndType(uri, "application/pdf")
                .addFlags(Intent.FLAG_GRANT_READ_URI_PERMISSION);
    }

    /** The package that opens PDFs, empty while Android asks each time. */
    public static String current(Context context) {
        PackageManager packages = context.getPackageManager();
        Intent any = view(Uri.parse("content://" + authority(context) + "/any.pdf"));
        ResolveInfo found = packages.resolveActivity(any, PackageManager.MATCH_DEFAULT_ONLY);
        if (found == null) return "";
        // Otherwise it is the window Android asks in.
        for (ResolveInfo app : packages.queryIntentActivities(any, PackageManager.MATCH_DEFAULT_ONLY))
            if (app.activityInfo.packageName.equals(found.activityInfo.packageName))
                return app.activityInfo.packageName;
        return "";
    }

    /** Opens a PDF of our own, so that Android asks with what. */
    public static boolean ask(Activity activity, String pdf) {
        try {
            Uri uri = FileProvider.getUriForFile(activity, authority(activity), new File(pdf));
            String now = current(activity);
            if (!now.isEmpty() && !now.equals(activity.getPackageName())) reopen(activity, uri);
            activity.startActivity(view(uri));
            return true;
        } catch (RuntimeException e) {
            return false;
        }
    }

    /** Android keeps to another app until there is a new one for PDFs. For a moment there is. */
    private static void reopen(Activity activity, Uri uri) {
        PackageManager packages = activity.getPackageManager();
        ComponentName another = new ComponentName(activity, "com.openpdfstudio.android.NewForPdf");
        packages.setComponentEnabledSetting(another,
                PackageManager.COMPONENT_ENABLED_STATE_ENABLED, PackageManager.DONT_KILL_APP);
        try {
            // It notices where an app is to be started. This way none is, as it would have to ask.
            if (Build.VERSION.SDK_INT >= 30)
                activity.startActivity(view(uri).addFlags(Intent.FLAG_ACTIVITY_REQUIRE_DEFAULT));
            else
                packages.resolveActivity(view(uri), PackageManager.MATCH_DEFAULT_ONLY);
        } catch (ActivityNotFoundException e) {
            // as expected
        } finally {
            packages.setComponentEnabledSetting(another,
                    PackageManager.COMPONENT_ENABLED_STATE_DISABLED, PackageManager.DONT_KILL_APP);
        }
    }
}
