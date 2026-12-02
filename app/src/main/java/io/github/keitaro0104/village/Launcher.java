package io.github.keitaro0104.village;

import android.app.Activity;
import android.app.AlertDialog;
import android.content.ContentResolver;
import android.content.ContentValues;
import android.content.Intent;
import android.content.pm.PackageInfo;
import android.graphics.Color;
import android.net.Uri;
import android.os.Build;
import android.os.Bundle;
import android.provider.MediaStore;
import android.view.Gravity;
import android.view.View;
import android.view.ViewGroup;
import android.widget.Button;
import android.widget.FrameLayout;
import android.widget.HorizontalScrollView;
import android.widget.LinearLayout;
import android.widget.ScrollView;
import android.widget.TextView;
import android.widget.Toast;

import java.io.File;
import java.io.FileWriter;
import java.io.OutputStream;
import java.nio.charset.StandardCharsets;
import java.nio.file.Files;
import java.text.SimpleDateFormat;
import java.util.Date;
import java.util.Locale;

/**
 * S1 skeleton of the launcher, modelled on RavenXior's FoMT/AWL launcher:
 * one screen, a row of tabs, a Play button, and everything the tabs set will
 * later be written to config.txt for the runtime to read (step S2).
 * Tab contents are honest placeholders that say what each tab will hold.
 */
public class Launcher extends Activity {

    private static final String[] TABS = {
            "Game", "Tampilan", "Kontrol", "Touch screen", "Mods", "Lanjutan", "Debug", "RAM"
    };

    private FrameLayout content;
    private Button[] tabButtons;
    private String versionLabel = "?";

    @Override
    protected void onCreate(Bundle savedInstanceState) {
        super.onCreate(savedInstanceState);
        try {
            PackageInfo pi = getPackageManager().getPackageInfo(getPackageName(), 0);
            versionLabel = pi.versionName + " (" + pi.versionCode + ")";
        } catch (Throwable ignored) {
        }

        LinearLayout root = new LinearLayout(this);
        root.setOrientation(LinearLayout.VERTICAL);
        root.setPadding(24, 16, 24, 16);

        TextView title = new TextView(this);
        title.setText("Village in the Shade — Launcher " + versionLabel);
        title.setTextSize(20);
        root.addView(title);

        LinearLayout actions = new LinearLayout(this);
        actions.setOrientation(LinearLayout.HORIZONTAL);

        Button play = new Button(this);
        play.setText("Play");
        play.setOnClickListener(v -> onPlay());
        actions.addView(play, new LinearLayout.LayoutParams(
                0, ViewGroup.LayoutParams.WRAP_CONTENT, 1));

        Button imp = new Button(this);
        imp.setText("Impor game");
        imp.setOnClickListener(v ->
                startActivity(new Intent(this, ImportActivity.class)));
        actions.addView(imp, new LinearLayout.LayoutParams(
                0, ViewGroup.LayoutParams.WRAP_CONTENT, 1));

        Button controls = new Button(this);
        controls.setText("Editor kontrol");
        controls.setOnClickListener(v ->
                startActivity(new Intent(this, ControlsEditor.class)));
        actions.addView(controls, new LinearLayout.LayoutParams(
                0, ViewGroup.LayoutParams.WRAP_CONTENT, 1));
        root.addView(actions);

        // Tab bar
        LinearLayout tabRow = new LinearLayout(this);
        tabRow.setOrientation(LinearLayout.HORIZONTAL);
        tabButtons = new Button[TABS.length];
        for (int i = 0; i < TABS.length; i++) {
            final int idx = i;
            Button b = new Button(this);
            b.setText(TABS[i]);
            b.setOnClickListener(v -> showTab(idx));
            tabRow.addView(b);
            tabButtons[i] = b;
        }
        HorizontalScrollView tabScroll = new HorizontalScrollView(this);
        tabScroll.addView(tabRow);
        root.addView(tabScroll);

        content = new FrameLayout(this);
        root.addView(content, new LinearLayout.LayoutParams(
                ViewGroup.LayoutParams.MATCH_PARENT, 0, 1));

        setContentView(root);
        showTab(0);
    }

    private void showTab(int idx) {
        for (int i = 0; i < tabButtons.length; i++) {
            tabButtons[i].setTextColor(i == idx ? Color.BLUE : Color.BLACK);
        }
        ScrollView scroll = new ScrollView(this);
        LinearLayout body = new LinearLayout(this);
        body.setOrientation(LinearLayout.VERTICAL);
        body.setPadding(8, 12, 8, 12);
        TextView text = new TextView(this);
        text.setTextSize(16);
        text.setText(tabText(TABS[idx]));
        body.addView(text);
        if (TABS[idx].equals("Debug")) {
            Button export = new Button(this);
            export.setText("Export log");
            export.setOnClickListener(v -> exportLog());
            body.addView(export);
        }
        scroll.addView(body);
        content.removeAllViews();
        content.addView(scroll);
    }

    private String tabText(String tab) {
        File dir = DataFolder.dir(this);
        switch (tab) {
            case "Game":
                return "Tab Game (anak tangga S2): pilihan permainan yang nanti ditulis ke "
                        + "config.txt — batas fps, bayangan, perbaikan khusus game.\n\n"
                        + "Folder data: " + dir.getAbsolutePath() + "\n"
                        + "Status game: " + (hasGame()
                                ? "exefs/main ditemukan."
                                : "belum ada game. Pakai tombol Impor game.");
            case "Tampilan":
                return "Tab Tampilan (S2): resolusi render, upscale, anti-aliasing.";
            case "Kontrol":
                return "Tab Kontrol: pemetaan gamepad. Editor tata letak tombol ada di "
                        + "tombol Editor kontrol di atas.";
            case "Touch screen":
                return "Tab Touch screen: gamepad layar, termasuk tombol tanda bug \"!\" "
                        + "seperti di FoMT (nanti).";
            case "Mods":
                return "Tab Mods: mod format Atmosphere di folder mods/<Nama>/ (romfs, exefs, "
                        + "exefs_patches) — nanti, mengikuti pola yang sama.";
            case "Lanjutan":
                return "Tab Lanjutan: memori yang terlihat oleh game dan opsi ahli lain (S2).";
            case "Debug":
                return "Tab Debug: ekspor log dan opsi diagnosis.\n\n"
                        + "Versi aplikasi: " + versionLabel + "\n"
                        + "Folder data: " + dir.getAbsolutePath() + "\n"
                        + "Crash handler terpasang sejak VillageApp (kode pertama aplikasi).";
            case "RAM":
                return "Tab RAM (S2): preset hemat RAM seperti di AWL — game melihat 3,2 GB "
                        + "seperti Switch, atau lebih kecil untuk HP kelas bawah.";
            default:
                return tab;
        }
    }

    private boolean hasGame() {
        File main = new File(DataFolder.dir(this), "exefs/main");
        return main.isFile();
    }

    private void onPlay() {
        if (!hasGame()) {
            new AlertDialog.Builder(this)
                    .setTitle("Belum ada game")
                    .setMessage("Folder data belum berisi exefs/main. Impor game dulu, "
                            + "atau salin folder exefs ke folder data:\n"
                            + DataFolder.dir(this).getAbsolutePath())
                    .setPositiveButton("OK", null)
                    .show();
            return;
        }
        startActivity(new Intent(this, GameActivity.class));
    }

    /** One-file log export, the way FoMT writes Download/fomt-log.txt. */
    private void exportLog() {
        String stamp = new SimpleDateFormat("yyyy-MM-dd HH:mm:ss", Locale.US)
                .format(new Date());
        StringBuilder sb = new StringBuilder();
        sb.append("=== SUMMARY: village launcher ").append(versionLabel)
                .append(", exported ").append(stamp).append(" ===\n");
        sb.append("Data folder: ").append(DataFolder.dir(this)).append("\n\n");
        appendFile(sb, new File(DataFolder.dir(this), "nx.log"), "nx.log");
        appendFile(sb, new File(DataFolder.dir(this), "launcher_crash.txt"),
                "launcher_crash.txt");
        appendFile(sb, new File(getFilesDir(), "launcher_crash.txt"),
                "launcher_crash.txt (app folder)");

        String name = "village-log.txt";
        try {
            if (Build.VERSION.SDK_INT >= 29) {
                ContentValues values = new ContentValues();
                values.put(MediaStore.Downloads.DISPLAY_NAME, name);
                values.put(MediaStore.Downloads.MIME_TYPE, "text/plain");
                ContentResolver cr = getContentResolver();
                Uri uri = cr.insert(MediaStore.Downloads.EXTERNAL_CONTENT_URI, values);
                if (uri == null) throw new IllegalStateException("insert returned null");
                try (OutputStream out = cr.openOutputStream(uri)) {
                    out.write(sb.toString().getBytes(StandardCharsets.UTF_8));
                }
                toast("Log diekspor ke Download/" + name);
            } else {
                File out = new File(DataFolder.dir(this), name);
                try (FileWriter w = new FileWriter(out)) {
                    w.write(sb.toString());
                }
                toast("Log diekspor ke " + out.getAbsolutePath());
            }
        } catch (Throwable e) {
            toast("Export log gagal: " + e.getMessage());
        }
    }

    private void appendFile(StringBuilder sb, File f, String label) {
        sb.append("=== ").append(label).append(" ===\n");
        try {
            if (f.isFile()) {
                sb.append(new String(Files.readAllBytes(f.toPath()),
                        StandardCharsets.UTF_8));
            } else {
                sb.append("(tidak ada)\n");
            }
        } catch (Throwable e) {
            sb.append("(gagal dibaca: ").append(e.getMessage()).append(")\n");
        }
        sb.append("\n");
    }

    private void toast(String msg) {
        Toast toast = Toast.makeText(this, msg, Toast.LENGTH_LONG);
        toast.setGravity(Gravity.CENTER, 0, 0);
        toast.show();
    }
}
