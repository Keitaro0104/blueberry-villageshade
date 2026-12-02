package io.github.keitaro0104.village;

import android.content.Context;
import android.os.Environment;

import java.io.File;

/**
 * Where the launcher and the runtime meet: one folder of small text files,
 * the same contract RavenXior's apps use ("SOS AWL" / "SOS FoMT").
 * Ours is "SOS Village" on the internal storage root, with the app's own
 * external files dir as fallback when the root folder cannot be created.
 */
public final class DataFolder {

    public static final String FOLDER_NAME = "SOS Village";

    private DataFolder() {}

    public static File dir(Context ctx) {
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
        File fallback = ctx.getExternalFilesDir(null);
        return fallback != null ? fallback : ctx.getFilesDir();
    }
}
