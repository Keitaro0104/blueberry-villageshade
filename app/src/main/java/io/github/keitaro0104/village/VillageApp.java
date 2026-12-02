package io.github.keitaro0104.village;

import android.app.Application;

import java.io.File;
import java.io.FileWriter;
import java.io.PrintWriter;
import java.io.StringWriter;
import java.text.SimpleDateFormat;
import java.util.Date;
import java.util.Locale;

/**
 * The application's first code. Installs the global crash handler before any
 * activity loads, so even a launcher that dies before its own onCreate leaves
 * a launcher_crash.txt behind (the pattern from RavenXior's AwlApp/FomtApp).
 */
public class VillageApp extends Application {

    @Override
    public void onCreate() {
        super.onCreate();
        final Thread.UncaughtExceptionHandler previous =
                Thread.getDefaultUncaughtExceptionHandler();
        Thread.setDefaultUncaughtExceptionHandler((thread, error) -> {
            try {
                StringWriter sw = new StringWriter();
                error.printStackTrace(new PrintWriter(sw));
                String stamp = new SimpleDateFormat("yyyy-MM-dd HH:mm:ss", Locale.US)
                        .format(new Date());
                String body = "Village launcher crash " + stamp
                        + " (thread " + thread.getName() + ")\n" + sw + "\n";
                writeCrash(new File(getFilesDir(), "launcher_crash.txt"), body);
                writeCrash(new File(DataFolder.dir(this), "launcher_crash.txt"), body);
            } catch (Throwable ignored) {
                // the crash handler must never crash
            }
            if (previous != null) {
                previous.uncaughtException(thread, error);
            }
        });
    }

    private static void writeCrash(File file, String body) {
        try (FileWriter w = new FileWriter(file, true)) {
            w.write(body);
        } catch (Throwable ignored) {
            // best effort only
        }
    }
}
