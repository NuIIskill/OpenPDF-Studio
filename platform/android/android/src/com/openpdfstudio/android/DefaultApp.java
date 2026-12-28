package com.openpdfstudio.android;

import android.app.Activity;
import android.content.ActivityNotFoundException;
import android.content.ComponentName;
import android.content.Context;
import android.content.Intent;
import android.content.IntentFilter;
import android.content.pm.PackageManager;
import android.content.pm.ResolveInfo;
import android.net.Uri;
import android.os.Build;
import android.provider.Settings;

import androidx.core.content.FileProvider;

import java.io.File;
import java.util.ArrayList;
import java.util.List;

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

    private static Intent any(Context context) {
        return view(Uri.parse("content://" + authority(context) + "/any.pdf"));
    }

    /** The package that opens PDFs, empty while Android asks each time. */
    public static String current(Context context) {
        PackageManager packages = context.getPackageManager();
        ResolveInfo found = packages.resolveActivity(any(context), PackageManager.MATCH_DEFAULT_ONLY);
        if (found == null) return "";
        // Otherwise it is the window Android asks in.
        for (ResolveInfo app : packages.queryIntentActivities(any(context), PackageManager.MATCH_DEFAULT_ONLY))
            if (app.activityInfo.packageName.equals(found.activityInfo.packageName))
                return app.activityInfo.packageName;
        return "";
    }

    // The apps chosen before for PDFs, for a report: Android puts one of them at the top of its window.
    @SuppressWarnings("deprecation")
    private static List<ComponentName> before(Context context) {
        PackageManager packages = context.getPackageManager();
        Intent probe = any(context);
        List<ResolveInfo> handlers = packages.queryIntentActivities(probe, PackageManager.MATCH_DEFAULT_ONLY);
        List<IntentFilter> filters = new ArrayList<>();
        List<ComponentName> apps = new ArrayList<>();
        packages.getPreferredActivities(filters, apps, null);
        List<ComponentName> out = new ArrayList<>();
        for (int i = 0; i < apps.size(); i++) {
            if (filters.get(i).match(context.getContentResolver(), probe, false, "DefaultApp") < 0) continue;
            for (ResolveInfo handler : handlers)
                if (handler.activityInfo.packageName.equals(apps.get(i).getPackageName())
                        && handler.activityInfo.name.equals(apps.get(i).getClassName()))
                    out.add(apps.get(i));
        }
        return out;
    }

    /** Opens a PDF of our own, so that Android asks with what. */
    public static boolean ask(Activity activity, String pdf) {
        try {
            activity.startActivity(view(FileProvider.getUriForFile(activity, authority(activity), new File(pdf))));
            return true;
        } catch (RuntimeException e) {
            return false;
        }
    }

    public static String label(Context context, String app) {
        PackageManager packages = context.getPackageManager();
        try {
            return packages.getApplicationLabel(packages.getApplicationInfo(app, 0)).toString();
        } catch (PackageManager.NameNotFoundException e) {
            return app;
        }
    }

    /** The settings page where the user clears another app's defaults, all of them. */
    public static boolean showDefaults(Activity activity, String app) {
        Uri uri = Uri.fromParts("package", app, null);
        String[] pages = Build.VERSION.SDK_INT >= 31
                ? new String[] { Settings.ACTION_APP_OPEN_BY_DEFAULT_SETTINGS, Settings.ACTION_APPLICATION_DETAILS_SETTINGS }
                : new String[] { Settings.ACTION_APPLICATION_DETAILS_SETTINGS };
        for (String page : pages) {
            try {
                activity.startActivity(new Intent(page, uri));
                return true;
            } catch (ActivityNotFoundException e) {
                // try the next
            }
        }
        return false;
    }

    /** What Android knows about PDFs here, for a report when it does not keep the choice. */
    @SuppressWarnings("deprecation")
    public static String details(Context context) {
        PackageManager packages = context.getPackageManager();
        StringBuilder out = new StringBuilder();
        out.append("Android ").append(Build.VERSION.RELEASE).append(" (API ").append(Build.VERSION.SDK_INT)
                .append("), ").append(Build.MANUFACTURER).append(' ').append(Build.MODEL).append('\n');
        ResolveInfo found = packages.resolveActivity(any(context), PackageManager.MATCH_DEFAULT_ONLY);
        out.append("opens with: ").append(found == null ? "-" : name(found)).append('\n');
        List<IntentFilter> filters = new ArrayList<>();
        List<ComponentName> ours = new ArrayList<>();
        packages.getPreferredActivities(filters, ours, context.getPackageName());
        out.append("kept for this app: ").append(ours.size()).append('\n');
        for (ComponentName app : before(context)) out.append("chosen before: ").append(app.flattenToShortString()).append('\n');
        for (ResolveInfo app : packages.queryIntentActivities(any(context), PackageManager.MATCH_DEFAULT_ONLY))
            out.append(name(app)).append(" p").append(app.priority).append(app.isDefault ? " default" : "").append('\n');
        return out.toString();
    }

    private static String name(ResolveInfo info) {
        return info.activityInfo.packageName + "/" + info.activityInfo.name;
    }
}
