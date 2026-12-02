package io.github.keitaro0104.village;

import android.Manifest;
import android.app.Activity;
import android.app.AlertDialog;
import android.content.ContentResolver;
import android.content.ContentValues;
import android.content.Intent;
import android.content.pm.PackageInfo;
import android.content.pm.PackageManager;
import android.graphics.Color;
import android.net.Uri;
import android.os.Build;
import android.os.Bundle;
import android.provider.MediaStore;
import android.provider.Settings;
import android.graphics.Insets;
import android.view.Gravity;
import android.view.View;
import android.view.ViewGroup;
import android.view.WindowInsets;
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
 * The launcher, modelled on RavenXior's FoMT/AWL launcher: one screen, a row
 * of tabs, a Play button. Since S2 the Game, Tampilan and RAM tabs hold real
 * choices that are written to config.txt (see Config); the runtime will read
 * that file at Play (S4+). A hand-edited config.txt wins over the launcher.
 */
public class Launcher extends Activity {

    private static final String[] TABS = {
            "Game", "Tampilan", "Kontrol", "Touch screen", "Mods", "Lanjutan", "Debug", "RAM"
    };

    private FrameLayout content;
    private Button[] tabButtons;
    private String versionLabel = "?";
    private Config config;
    private String shownFolder;

    @Override
    protected void onCreate(Bundle savedInstanceState) {
        super.onCreate(savedInstanceState);
        try {
            PackageInfo pi = getPackageManager().getPackageInfo(getPackageName(), 0);
            versionLabel = pi.versionName + " (" + pi.versionCode + ")";
        } catch (Throwable ignored) {
        }
        shownFolder = DataFolder.dir(this).getAbsolutePath();
        config = Config.load(DataFolder.dir(this));

        LinearLayout root = new LinearLayout(this);
        root.setOrientation(LinearLayout.VERTICAL);
        root.setPadding(24, 16, 24, 16);

        TextView title = new TextView(this);
        title.setText("Village in the Shade — Launcher " + versionLabel);
        title.setTextSize(20);
        root.addView(title);

        if (!DataFolder.rootActive(this)) {
            root.addView(permissionCard());
        }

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
        // Targeting SDK 35 makes the window edge-to-edge on Android 15/16:
        // without this, the top of the layout (title, Play/Import buttons)
        // slides under the system bars on some phones and looks missing.
        root.setOnApplyWindowInsetsListener((v, insets) -> {
            Insets bars = insets.getInsets(WindowInsets.Type.systemBars());
            v.setPadding(24 + bars.left, 16 + bars.top,
                    24 + bars.right, 16 + bars.bottom);
            return insets;
        });
        showTab(0);
    }

    @Override
    protected void onResume() {
        super.onResume();
        // Coming back from the permission settings can move the data folder.
        if (!DataFolder.dir(this).getAbsolutePath().equals(shownFolder)) {
            recreate();
        }
    }

    /** First-run card, the onboarding step the reference apps also have. */
    private View permissionCard() {
        LinearLayout card = new LinearLayout(this);
        card.setOrientation(LinearLayout.VERTICAL);
        card.setPadding(8, 8, 8, 8);
        TextView text = new TextView(this);
        text.setTextSize(15);
        text.setText("Folder data masih di folder aplikasi. Aktifkan Akses semua file "
                + "supaya folder datanya jadi \"" + DataFolder.FOLDER_NAME
                + "\" di penyimpanan utama, seperti aplikasi acuan.");
        card.addView(text);
        Button grant = new Button(this);
        grant.setText("Buka pengaturan izin");
        grant.setOnClickListener(v -> openPermissionSettings());
        card.addView(grant);
        return card;
    }

    private void openPermissionSettings() {
        if (Build.VERSION.SDK_INT >= 30) {
            try {
                Intent intent = new Intent(
                        Settings.ACTION_MANAGE_APP_ALL_FILES_ACCESS_PERMISSION,
                        Uri.parse("package:" + getPackageName()));
                startActivity(intent);
                return;
            } catch (Throwable ignored) {
                try {
                    startActivity(new Intent(
                            Settings.ACTION_MANAGE_ALL_FILES_ACCESS_PERMISSION));
                    return;
                } catch (Throwable ignoredAgain) {
                    // fall through to the legacy request
                }
            }
        }
        if (checkSelfPermission(Manifest.permission.WRITE_EXTERNAL_STORAGE)
                != PackageManager.PERMISSION_GRANTED) {
            requestPermissions(
                    new String[]{Manifest.permission.WRITE_EXTERNAL_STORAGE}, 7);
        }
    }

    private void showTab(int idx) {
        for (int i = 0; i < tabButtons.length; i++) {
            tabButtons[i].setTextColor(i == idx ? Color.BLUE : Color.BLACK);
        }
        String tab = TABS[idx];
        ScrollView scroll = new ScrollView(this);
        LinearLayout body = new LinearLayout(this);
        body.setOrientation(LinearLayout.VERTICAL);
        body.setPadding(8, 12, 8, 12);

        if (tab.equals("Game")) {
            // The game status also lives inside the tab, with its own import
            // button, so it can never be lost with the top button row.
            TextView gameStatus = new TextView(this);
            gameStatus.setTextSize(16);
            gameStatus.setText(tabText("Game"));
            body.addView(gameStatus);
            Button importHere = new Button(this);
            importHere.setText("Impor game");
            importHere.setOnClickListener(v ->
                    startActivity(new Intent(this, ImportActivity.class)));
            body.addView(importHere);
        }
        boolean hasOpts = false;
        for (Config.Opt o : Config.OPTS) {
            if (o.tab.equals(tab)) {
                hasOpts = true;
                body.addView(optRow(o));
            }
        }
        if (hasOpts) {
            TextView note = new TextView(this);
            note.setTextSize(14);
            note.setText("Pilihan ditulis ke config.txt di folder data; runtime "
                    + "membacanya saat Play. Mengedit config.txt dengan tangan juga "
                    + "boleh, launcher tidak akan menimpanya.");
            body.addView(note);
        } else {
            TextView text = new TextView(this);
            text.setTextSize(16);
            text.setText(tabText(tab));
            body.addView(text);
        }
        if (tab.equals("Debug")) {
            Button export = new Button(this);
            export.setText("Export log");
            export.setOnClickListener(v -> exportLog());
            body.addView(export);
        }
        scroll.addView(body);
        content.removeAllViews();
        content.addView(scroll);
    }

    /** One settings row: a label and a button that cycles the value. */
    private View optRow(Config.Opt o) {
        LinearLayout row = new LinearLayout(this);
        row.setOrientation(LinearLayout.HORIZONTAL);
        row.setPadding(0, 6, 0, 6);
        TextView label = new TextView(this);
        label.setTextSize(16);
        label.setText(o.label);
        row.addView(label, new LinearLayout.LayoutParams(
                0, ViewGroup.LayoutParams.WRAP_CONTENT, 1));
        Button value = new Button(this);
        value.setText(o.valueLabels[config.get(o)]);
        value.setOnClickListener(v -> {
            config.cycle(o);
            config.save(DataFolder.dir(this));
            value.setText(o.valueLabels[config.get(o)]);
        });
        row.addView(value);
        return row;
    }

    private String tabText(String tab) {
        File dir = DataFolder.dir(this);
        switch (tab) {
            case "Game": {
                File main = new File(DataFolder.dir(this), "exefs/main");
                if (!main.isFile()) {
                    return "Status game: belum ada game. Pakai tombol Impor game.";
                }
                String id = NsoInfo.buildId(main);
                if (id == null) {
                    return "Status game: exefs/main ada, tapi bukan file NSO yang valid.";
                }
                return NsoInfo.matchesExpected(id)
                        ? "Status game: exefs/main ditemukan, build ID cocok (" + id + ")."
                        : "Status game: exefs/main ditemukan, tapi build ID TIDAK cocok ("
                                + id + "). Port ini hanya menerima build "
                                + NsoInfo.EXPECTED_MAIN_BUILD_ID + ".";
            }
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
                return "Tab Lanjutan: opsi ahli lain, menyusul.";
            case "Debug":
                return "Tab Debug: ekspor log dan opsi diagnosis.\n\n"
                        + "Versi aplikasi: " + versionLabel + "\n"
                        + "Folder data: " + dir.getAbsolutePath() + "\n"
                        + "Config: " + new File(dir, "config.txt").getAbsolutePath() + "\n"
                        + "Crash handler terpasang sejak VillageApp (kode pertama aplikasi).";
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
        String id = NsoInfo.buildId(new File(DataFolder.dir(this), "exefs/main"));
        if (!NsoInfo.matchesExpected(id)) {
            new AlertDialog.Builder(this)
                    .setTitle("Build tidak didukung")
                    .setMessage("exefs/main ini build-nya " + id + ", sedangkan port ini "
                            + "hanya menerima build " + NsoInfo.EXPECTED_MAIN_BUILD_ID
                            + " (Village in the Shade, title 0100254027E50000).")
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
        appendFile(sb, new File(DataFolder.dir(this), "config.txt"), "config.txt");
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
