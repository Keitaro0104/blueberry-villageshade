package io.github.keitaro0104.village;

import android.app.Activity;
import android.content.Intent;
import android.net.Uri;
import android.os.Bundle;
import android.view.ViewGroup;
import android.widget.Button;
import android.widget.LinearLayout;
import android.widget.TextView;

import java.io.File;
import java.io.FileOutputStream;
import java.io.InputStream;
import java.io.OutputStream;

/**
 * The importer frame, running in its own :import process like the reference
 * apps. S3 covers the folder route: the owner's dump is already an exefs
 * folder, so importing means copying it into the data folder and verifying
 * the exefs/main build ID — the exact-build lock every port in this family
 * has. The .nsp/.xci route (decrypting NCAs with the owner's prod.keys)
 * belongs to the real importer rung later; nothing here needs keys.
 */
public class ImportActivity extends Activity {

    private static final int REQ_FOLDER = 1;
    private static final int REQ_MAIN_FILE = 2;
    private static final String[] EXEFS_FILES = {"main", "sdk", "rtld", "main.npdm"};

    private TextView status;

    @Override
    protected void onCreate(Bundle savedInstanceState) {
        super.onCreate(savedInstanceState);

        LinearLayout root = new LinearLayout(this);
        root.setOrientation(LinearLayout.VERTICAL);
        root.setPadding(24, 24, 24, 24);

        TextView title = new TextView(this);
        title.setTextSize(20);
        title.setText("Impor game");
        root.addView(title);

        TextView intro = new TextView(this);
        intro.setTextSize(15);
        intro.setText("Pilih folder exefs dari dump milikmu. Isinya (main, sdk, rtld, "
                + "main.npdm) disalin ke folder data, lalu build ID exefs/main "
                + "diperiksa: port ini hanya menerima build yang persis sama, "
                + "seperti aplikasi acuan.\n");
        root.addView(intro);

        Button folder = new Button(this);
        folder.setText("Pilih folder exefs");
        folder.setOnClickListener(v -> {
            Intent intent = new Intent(Intent.ACTION_OPEN_DOCUMENT_TREE);
            startActivityForResult(intent, REQ_FOLDER);
        });
        root.addView(folder);

        Button single = new Button(this);
        single.setText("Pilih file main saja");
        single.setOnClickListener(v -> {
            Intent intent = new Intent(Intent.ACTION_OPEN_DOCUMENT);
            intent.addCategory(Intent.CATEGORY_OPENABLE);
            intent.setType("*/*");
            startActivityForResult(intent, REQ_MAIN_FILE);
        });
        root.addView(single);

        status = new TextView(this);
        status.setTextSize(15);
        root.addView(status, new LinearLayout.LayoutParams(
                ViewGroup.LayoutParams.MATCH_PARENT,
                ViewGroup.LayoutParams.WRAP_CONTENT));

        setContentView(root);
        refreshStatus();
    }

    private File exefsDir() {
        return new File(DataFolder.dir(this), "exefs");
    }

    private void refreshStatus() {
        status.setText(verdict());
    }

    private String verdict() {
        File main = new File(exefsDir(), "main");
        if (!main.isFile()) {
            return "\nStatus: belum ada exefs/main di folder data.\nFolder data: "
                    + DataFolder.dir(this).getAbsolutePath();
        }
        if (main.length() == 0) {
            return "\nStatus: exefs/main ada, tapi ukurannya 0 byte — itu sisa salinan "
                    + "yang gagal, bukan file game. Impor ulang; salinan yang gagal "
                    + "tidak lagi menimpa file yang ada mulai versi ini.";
        }
        String id = NsoInfo.buildId(main);
        if (id == null) {
            return "\nStatus: exefs/main ada (" + main.length()
                    + " byte), tapi bukan file NSO yang valid.";
        }
        if (NsoInfo.matchesExpected(id)) {
            return "\nStatus: exefs/main ditemukan dan build ID COCOK.\nBuild ID: "
                    + id + "\nGame siap untuk anak tangga berikutnya (Play + Prepare).";
        }
        return "\nStatus: exefs/main ditemukan, tapi build ID TIDAK cocok.\n"
                + "Terbaca: " + id + "\nDiterima: " + NsoInfo.EXPECTED_MAIN_BUILD_ID
                + "\nPort ini dikunci ke satu build persis, jadi file ini ditolak.";
    }

    @Override
    protected void onActivityResult(int requestCode, int resultCode, Intent data) {
        super.onActivityResult(requestCode, resultCode, data);
        if (resultCode != RESULT_OK || data == null || data.getData() == null) {
            return;
        }
        Uri uri = data.getData();
        if (requestCode == REQ_FOLDER) {
            copyFromTree(uri);
        } else if (requestCode == REQ_MAIN_FILE) {
            copyOne(uri, "main");
        }
    }

    /** Copies the four exefs files out of the picked folder, on a background thread. */
    private void copyFromTree(Uri treeUri) {
        status.setText("\nMenyalin dari folder yang dipilih...");
        new Thread(() -> {
            StringBuilder report = new StringBuilder();
            try {
                String treeId = android.provider.DocumentsContract
                        .getTreeDocumentId(treeUri);
                Uri childrenUri = android.provider.DocumentsContract
                        .buildChildDocumentsUriUsingTree(treeUri, treeId);
                int copied = 0;
                try (android.database.Cursor cursor = getContentResolver().query(childrenUri,
                        new String[]{
                                android.provider.DocumentsContract.Document.COLUMN_DOCUMENT_ID,
                                android.provider.DocumentsContract.Document.COLUMN_DISPLAY_NAME},
                        null, null, null)) {
                    while (cursor != null && cursor.moveToNext()) {
                        String docId = cursor.getString(0);
                        String name = cursor.getString(1);
                        if (!isExefsFile(name)) continue;
                        Uri docUri = android.provider.DocumentsContract
                                .buildDocumentUriUsingTree(treeUri, docId);
                        if (copyOneFile(docUri, new File(exefsDir(), name), report)) {
                            copied++;
                        }
                    }
                }
                if (copied == 0) {
                    report.append("Tidak ada file exefs (main/sdk/rtld/main.npdm) yang "
                            + "berhasil disalin dari folder itu. Pilih folder exefs-nya "
                            + "langsung, bukan folder di atasnya.");
                }
            } catch (Throwable e) {
                report.append("Gagal membaca folder: ").append(e.getMessage());
            }
            String text = report.toString();
            runOnUiThread(() -> status.setText("\n" + text + verdict()));
        }).start();
    }

    private void copyOne(Uri uri, String targetName) {
        status.setText("\nMenyalin file main...");
        new Thread(() -> {
            StringBuilder report = new StringBuilder();
            copyOneFile(uri, new File(exefsDir(), targetName), report);
            String text = report.toString();
            runOnUiThread(() -> status.setText("\n" + text + verdict()));
        }).start();
    }

    private boolean isExefsFile(String name) {
        for (String f : EXEFS_FILES) {
            if (f.equals(name)) return true;
        }
        return false;
    }

    /**
     * Copies via a .tmp sibling and only replaces the target after a complete,
     * non-empty copy, so a failed copy can never leave a 0-byte file behind or
     * destroy a good file that was already there. Reports the byte count.
     */
    private boolean copyOneFile(Uri from, File to, StringBuilder report) {
        File tmp = new File(to.getParentFile(), to.getName() + ".tmp");
        long total = 0;
        try {
            to.getParentFile().mkdirs();
            try (InputStream in = getContentResolver().openInputStream(from);
                 OutputStream out = new FileOutputStream(tmp)) {
                if (in == null) throw new IllegalStateException("stream null");
                byte[] buffer = new byte[128 * 1024];
                int n;
                while ((n = in.read(buffer)) > 0) {
                    out.write(buffer, 0, n);
                    total += n;
                }
            }
            if (total == 0) {
                tmp.delete();
                report.append("gagal: ").append(to.getName())
                        .append(" — sumber memberi 0 byte.\n");
                return false;
            }
            if (to.exists() && !to.delete()) {
                tmp.delete();
                report.append("gagal: ").append(to.getName())
                        .append(" — file lama tidak bisa diganti.\n");
                return false;
            }
            if (!tmp.renameTo(to)) {
                tmp.delete();
                report.append("gagal: ").append(to.getName())
                        .append(" — salinan tidak bisa dipasang.\n");
                return false;
            }
            report.append("tersalin: ").append(to.getName())
                    .append(" (").append(total).append(" byte)\n");
            return true;
        } catch (Throwable e) {
            tmp.delete();
            report.append("gagal: ").append(to.getName())
                    .append(" — ").append(e.getMessage()).append('\n');
            return false;
        }
    }
}
