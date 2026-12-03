package io.github.keitaro0104.village;

import android.app.Activity;
import android.content.pm.PackageInfo;
import android.graphics.Color;
import android.os.Bundle;
import android.widget.ScrollView;
import android.widget.TextView;

import java.io.File;
import java.io.FileWriter;
import java.nio.charset.StandardCharsets;
import java.nio.file.Files;
import java.text.SimpleDateFormat;
import java.util.Date;
import java.util.List;
import java.util.Locale;

/**
 * Runs in its own :game process. There is no real runtime yet, so this
 * activity proves the Play flow end to end the way the real one will run
 * it - rotate nx.log, run the one-time Prepare step when the game files
 * changed, read config.txt, and show the session diagnostics on screen
 * and in nx.log, where the launcher's Export log picks them up. Since S5a
 * it also calls the native layer (cpp/nso_inspect.c) that parses and
 * decompresses the game's NSO files - the loader's foundation.
 *
 * S5m: the screen is shown FIRST and the diagnostics run on a worker
 * thread, publishing the text section by section - pressing Play no
 * longer means staring at a blank screen while the native passes run.
 */
public class GameActivity extends Activity {

    private static final boolean NATIVE_READY;

    static {
        boolean ok;
        try {
            System.loadLibrary("village_runtime");
            ok = true;
        } catch (Throwable e) {
            ok = false;
        }
        NATIVE_READY = ok;
    }

    /** Implemented in cpp/nso_inspect.c: parses and decompresses the NSOs. */
    private static native String nativeInspectNso(String exefsDir);

    /** Implemented in cpp/nso_inspect.c: maps the NSO segments into memory. */
    private static native String nativeMapNso(String exefsDir);

    /** Implemented in cpp/nso_inspect.c: applies same-module relocations. */
    private static native String nativeRelocateNso(String exefsDir);

    /** Implemented in cpp/nso_inspect.c: links imports across the modules. */
    private static native String nativeLinkNso(String exefsDir);

    /** Implemented in cpp/nso_inspect.c: first trapped execution of the inits. */
    private static native String nativeExecNso(String exefsDir);

    private TextView view;

    @Override
    protected void onCreate(Bundle savedInstanceState) {
        super.onCreate(savedInstanceState);

        final File dir = DataFolder.dir(this);
        final StringBuilder text = new StringBuilder();
        String stamp = new SimpleDateFormat("yyyy-MM-dd HH:mm:ss", Locale.US)
                .format(new Date());

        String version = "?";
        try {
            PackageInfo pi = getPackageManager().getPackageInfo(getPackageName(), 0);
            version = pi.versionName + " (" + pi.versionCode + ")";
        } catch (Throwable ignored) {
        }

        text.append("Village in the Shade - sesi game (S5b, pemetaan memori)\n");
        text.append("Waktu: ").append(stamp).append('\n');
        text.append("Launcher: ").append(version).append('\n');
        text.append("Folder data: ").append(dir.getAbsolutePath()).append("\n\n");
        text.append("Sedang berjalan - layar ini diperbarui per bagian.\n");

        // Show the screen FIRST (S5m), then run the diagnostics on a
        // worker thread; each finished section is published to the
        // screen and to nx.log as it completes.
        view = new TextView(this);
        view.setText(text.toString());
        view.setTextColor(Color.WHITE);
        view.setTextSize(15);
        view.setPadding(32, 32, 32, 32);
        view.setBackgroundColor(Color.BLACK);
        ScrollView scroll = new ScrollView(this);
        scroll.setBackgroundColor(Color.BLACK);
        scroll.addView(view);
        setContentView(scroll);
        rotateLog(dir);
        writeLog(dir, text.toString());

        Thread worker = new Thread(() -> runDiagnostics(dir, text),
                "village-diag");
        worker.setDaemon(true);
        worker.start();
    }

    /** Publishes the text built so far to the screen and to nx.log. */
    private void publish(File dir, StringBuilder text) {
        final String snapshot = text.toString();
        writeLog(dir, snapshot);
        runOnUiThread(() -> {
            if (!isFinishing() && view != null) {
                view.setText(snapshot);
            }
        });
    }

    private void runDiagnostics(File dir, StringBuilder text) {
        File main = new File(dir, "exefs/main");
        String id = NsoInfo.buildId(main);
        text.append("\nBuild ID main: ").append(id == null ? "(tidak terbaca)" : id)
                .append('\n');
        text.append("Status build: ")
                .append(id != null && NsoInfo.matchesExpected(id)
                        ? "COCOK - kunci Play lolos" : "TIDAK COCOK")
                .append("\n");
        publish(dir, text);

        if (Prepare.needsPrepare(dir)) {
            text.append("\nPrepare: diperlukan - menjalankan persiapan...\n");
            publish(dir, text);
            try {
                Prepare.run(dir, text);
                text.append("Prepare: selesai, penanda ditulis ke ")
                        .append("spirv/import.txt\n");
            } catch (Throwable e) {
                text.append("Prepare: GAGAL - ").append(e.getMessage()).append("\n");
            }
        } else {
            text.append("\nPrepare: sudah siap - penanda cocok dengan file game ")
                    .append("saat ini, langkah ini dilewati.\n");
        }
        publish(dir, text);

        text.append("\nconfig.txt yang dibaca runtime:\n");
        File configFile = new File(dir, "config.txt");
        try {
            List<String> lines = Files.readAllLines(configFile.toPath(),
                    StandardCharsets.UTF_8);
            for (String line : lines) {
                if (!line.isEmpty() && !line.startsWith("#")) {
                    text.append("  ").append(line).append('\n');
                }
            }
        } catch (Throwable e) {
            text.append("  (tidak ada - runtime akan pakai nilai bawaan)\n");
        }
        publish(dir, text);

        text.append("\nFile exefs:\n");
        for (String name : Prepare.FILES) {
            File f = new File(dir, "exefs/" + name);
            text.append("  ").append(name).append(" - ")
                    .append(f.isFile() ? f.length() + " byte" : "tidak ada")
                    .append('\n');
        }
        publish(dir, text);

        String exefs = new File(dir, "exefs").getAbsolutePath();

        text.append("\nPemeriksaan native (S5a):\n");
        if (NATIVE_READY) {
            try {
                text.append(nativeInspectNso(exefs));
            } catch (Throwable e) {
                text.append("native: panggilan gagal - ")
                        .append(e.getMessage()).append('\n');
            }
        } else {
            text.append("native: library village_runtime gagal dimuat\n");
        }
        publish(dir, text);

        text.append("\nPemetaan memori (S5b):\n");
        if (NATIVE_READY) {
            try {
                text.append(nativeMapNso(exefs));
            } catch (Throwable e) {
                text.append("peta: panggilan gagal - ")
                        .append(e.getMessage()).append('\n');
            }
        } else {
            text.append("peta: library village_runtime gagal dimuat\n");
        }
        publish(dir, text);

        text.append("\nRelokasi (S5c):\n");
        if (NATIVE_READY) {
            try {
                text.append(nativeRelocateNso(exefs));
            } catch (Throwable e) {
                text.append("relokasi: panggilan gagal - ")
                        .append(e.getMessage()).append('\n');
            }
        } else {
            text.append("relokasi: library village_runtime gagal dimuat\n");
        }
        publish(dir, text);

        text.append("\nPenautan antar-modul (S5d):\n");
        if (NATIVE_READY) {
            try {
                text.append(nativeLinkNso(exefs));
            } catch (Throwable e) {
                text.append("tautan: panggilan gagal - ")
                        .append(e.getMessage()).append('\n');
            }
        } else {
            text.append("tautan: library village_runtime gagal dimuat\n");
        }
        publish(dir, text);

        // S5k.1: flush everything so far to nx.log BEFORE the native
        // exec call - if the process dies inside it (as S5k did),
        // the log still proves how far the session got.
        text.append("\nEksekusi (S5n):\n");
        publish(dir, text);
        if (NATIVE_READY) {
            // S5n: while the exec runs (up to the 60 s watchdog), a
            // ticker updates ONLY the screen with the elapsed
            // seconds, so the long phase no longer looks frozen.
            final String baseText = text.toString();
            final long execStart = System.currentTimeMillis();
            final boolean[] execDone = {false};
            Thread ticker = new Thread(() -> {
                while (!execDone[0]) {
                    try {
                        Thread.sleep(2000);
                    } catch (InterruptedException e) {
                        return;
                    }
                    if (execDone[0]) {
                        return;
                    }
                    long secs = (System.currentTimeMillis() - execStart) / 1000;
                    final String msg = baseText
                            + "\nEksekusi berjalan… " + secs
                            + " detik (batas 60)\n";
                    runOnUiThread(() -> {
                        if (!isFinishing() && view != null) {
                            view.setText(msg);
                        }
                    });
                }
            }, "village-ticker");
            ticker.setDaemon(true);
            ticker.start();
            try {
                text.append(nativeExecNso(exefs));
            } catch (Throwable e) {
                text.append("jalan: panggilan gagal - ")
                        .append(e.getMessage()).append('\n');
            } finally {
                execDone[0] = true;
            }
        } else {
            text.append("jalan: library village_runtime gagal dimuat\n");
        }
        publish(dir, text);

        text.append("\nRuntime beneran belum ada - ini anak tangga ")
                .append("S5n (daftar thread di struct thread palsu ")
                .append("ditautkan sendiri seperti konstruktor aslinya; ")
                .append("detektor putaran menghentikan eksekusi yang ")
                .append("berputar di pola alamat yang sama; penghitung ")
                .append("detik berjalan selama eksekusi).\nBerikutnya: ")
                .append("apa pun yang ditunjuk log berikutnya.");
        publish(dir, text);
    }

    /** Moves the previous session's nx.log aside, once per session. */
    private void rotateLog(File dir) {
        File log = new File(dir, "nx.log");
        File prev = new File(dir, "nx.log.prev");
        try {
            if (log.isFile()) {
                if (prev.exists()) {
                    prev.delete();
                }
                log.renameTo(prev);
            }
        } catch (Throwable ignored) {
            // logging must never block the screen
        }
    }

    /** Writes this session's text to nx.log (rotation happens once). */
    private void writeLog(File dir, String text) {
        File log = new File(dir, "nx.log");
        try (FileWriter w = new FileWriter(log)) {
            w.write(text);
            w.write('\n');
        } catch (Throwable ignored) {
            // logging must never block the screen
        }
    }
}
