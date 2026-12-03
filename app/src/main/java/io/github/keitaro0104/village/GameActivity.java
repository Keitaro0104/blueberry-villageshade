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

    @Override
    protected void onCreate(Bundle savedInstanceState) {
        super.onCreate(savedInstanceState);

        File dir = DataFolder.dir(this);
        StringBuilder text = new StringBuilder();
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

        File main = new File(dir, "exefs/main");
        String id = NsoInfo.buildId(main);
        text.append("Build ID main: ").append(id == null ? "(tidak terbaca)" : id)
                .append('\n');
        text.append("Status build: ")
                .append(id != null && NsoInfo.matchesExpected(id)
                        ? "COCOK - kunci Play lolos" : "TIDAK COCOK")
                .append("\n\n");

        if (Prepare.needsPrepare(dir)) {
            text.append("Prepare: diperlukan - menjalankan persiapan...\n");
            try {
                Prepare.run(dir, text);
                text.append("Prepare: selesai, penanda ditulis ke ")
                        .append("spirv/import.txt\n\n");
            } catch (Throwable e) {
                text.append("Prepare: GAGAL - ").append(e.getMessage()).append("\n\n");
            }
        } else {
            text.append("Prepare: sudah siap - penanda cocok dengan file game ")
                    .append("saat ini, langkah ini dilewati.\n\n");
        }

        text.append("config.txt yang dibaca runtime:\n");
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
        text.append('\n');

        text.append("File exefs:\n");
        for (String name : Prepare.FILES) {
            File f = new File(dir, "exefs/" + name);
            text.append("  ").append(name).append(" - ")
                    .append(f.isFile() ? f.length() + " byte" : "tidak ada")
                    .append('\n');
        }
        text.append("\nPemeriksaan native (S5a):\n");
        if (NATIVE_READY) {
            try {
                String report = nativeInspectNso(
                        new File(dir, "exefs").getAbsolutePath());
                text.append(report);
            } catch (Throwable e) {
                text.append("native: panggilan gagal - ")
                        .append(e.getMessage()).append('\n');
            }
        } else {
            text.append("native: library village_runtime gagal dimuat\n");
        }

        text.append("\nPemetaan memori (S5b):\n");
        if (NATIVE_READY) {
            try {
                String mapReport = nativeMapNso(
                        new File(dir, "exefs").getAbsolutePath());
                text.append(mapReport);
            } catch (Throwable e) {
                text.append("peta: panggilan gagal - ")
                        .append(e.getMessage()).append('\n');
            }
        } else {
            text.append("peta: library village_runtime gagal dimuat\n");
        }

        text.append("\nRelokasi (S5c):\n");
        if (NATIVE_READY) {
            try {
                String relocReport = nativeRelocateNso(
                        new File(dir, "exefs").getAbsolutePath());
                text.append(relocReport);
            } catch (Throwable e) {
                text.append("relokasi: panggilan gagal - ")
                        .append(e.getMessage()).append('\n');
            }
        } else {
            text.append("relokasi: library village_runtime gagal dimuat\n");
        }

        text.append("\nPenautan antar-modul (S5d):\n");
        if (NATIVE_READY) {
            try {
                String linkReport = nativeLinkNso(
                        new File(dir, "exefs").getAbsolutePath());
                text.append(linkReport);
            } catch (Throwable e) {
                text.append("tautan: panggilan gagal - ")
                        .append(e.getMessage()).append('\n');
            }
        } else {
            text.append("tautan: library village_runtime gagal dimuat\n");
        }

        // S5k.1: flush everything so far to nx.log BEFORE the native
        // exec call - if the process dies inside it (as S5k did),
        // the log still proves how far the session got.
        writeLog(dir, text.toString());

        text.append("\nEksekusi (S5l):\n");
        if (NATIVE_READY) {
            try {
                String execReport = nativeExecNso(
                        new File(dir, "exefs").getAbsolutePath());
                text.append(execReport);
            } catch (Throwable e) {
                text.append("jalan: panggilan gagal - ")
                        .append(e.getMessage()).append('\n');
            }
        } else {
            text.append("jalan: library village_runtime gagal dimuat\n");
        }

        text.append("\nRuntime beneran belum ada - ini anak tangga ")
                .append("S5l (jaring pengaman offset mentah: lompatan ")
                .append("dan akses data lewat penunjuk yang belum ")
                .append("dibetulkan loader dialihkan penangan jebakan ")
                .append("ke alamat aslinya, semuanya dicatat).\n")
                .append("Berikutnya: SVC berikutnya yang muncul ")
                .append("dari log.");

        writeLog(dir, text.toString());

        TextView view = new TextView(this);
        view.setText(text.toString());
        view.setTextColor(Color.WHITE);
        view.setTextSize(15);
        view.setPadding(32, 32, 32, 32);
        view.setBackgroundColor(Color.BLACK);
        ScrollView scroll = new ScrollView(this);
        scroll.setBackgroundColor(Color.BLACK);
        scroll.addView(view);
        setContentView(scroll);
    }

    /** Rotates nx.log to nx.log.prev, then writes this session's text. */
    private void writeLog(File dir, String text) {
        File log = new File(dir, "nx.log");
        File prev = new File(dir, "nx.log.prev");
        try {
            if (log.isFile()) {
                if (prev.exists()) {
                    prev.delete();
                }
                log.renameTo(prev);
            }
            try (FileWriter w = new FileWriter(log)) {
                w.write(text);
                w.write('\n');
            }
        } catch (Throwable ignored) {
            // logging must never block the screen
        }
    }
}
