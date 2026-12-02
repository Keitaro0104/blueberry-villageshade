package io.github.keitaro0104.village;

import android.Manifest;
import android.content.Context;
import android.content.pm.PackageManager;
import android.os.Build;
import android.os.Environment;

import java.io.File;

/**
 * Where the launcher and the runtime meet: one folder of small text files,
 * the same contract RavenXior's apps use ("SOS AWL" / "SOS FoMT").
 * Ours is "SOS Village" on the internal storage root. That needs All files
 * access (the first-run permission the reference apps also ask for); without
 * it the app's own external files dir is the fallback.
 */
public final class DataFolder {

    public static final String FOLDER_NAME = "SOS Village";

    private DataFolder() {}

    /** True when the app may use the storage-root folder. */
    public static boolean rootActive(Context ctx) {
        if (Build.VERSION.SDK_INT >= 30) {
            return Environment.isExternalStorageManager();
        }
        return ctx.checkSelfPermission(Manifest.permission.WRITE_EXTERNAL_STORAGE)
                == PackageManager.PERMISSION_GRANTED;
    }

    public static File dir(Context ctx) {
        if (rootActive(ctx)) {
            try {
                File root = Environment.getExternalStorageDirectory();
                if (root != null) {
                    File d = new File(root, FOLDER_NAME);
                    if (d.isDirectory() || d.mkdirs()) {
                        return d;
                    }
                }
            } catch (Throwable ignored) {
                // fall through to the app folder
            }
        }
        File fallback = ctx.getExternalFilesDir(null);
        return fallback != null ? fallback : ctx.getFilesDir();
    }
}
