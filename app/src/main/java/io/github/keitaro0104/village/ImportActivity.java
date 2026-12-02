package io.github.keitaro0104.village;

import android.app.Activity;
import android.content.Intent;
import android.database.Cursor;
import android.net.Uri;
import android.os.Bundle;
import android.provider.OpenableColumns;
import android.view.ViewGroup;
import android.widget.Button;
import android.widget.LinearLayout;
import android.widget.TextView;

/**
 * Runs in its own :import process, like RavenXior's importer, so a heavy or
 * crashing import never takes the launcher down with it.
 * S1 is only the frame: file pickers that report what was chosen. The real
 * NSP/XCI importer arrives at step S3.
 */
public class ImportActivity extends Activity {

    private static final int PICK_GAME = 1;
    private static final int PICK_KEYS = 2;

    private TextView status;

    @Override
    protected void onCreate(Bundle savedInstanceState) {
        super.onCreate(savedInstanceState);

        LinearLayout root = new LinearLayout(this);
        root.setOrientation(LinearLayout.VERTICAL);
        root.setPadding(24, 16, 24, 16);

        TextView title = new TextView(this);
        title.setText("Impor game (kerangka S1)");
        title.setTextSize(20);
        root.addView(title);

        TextView info = new TextView(this);
        info.setTextSize(16);
        info.setText("Proses terpisah :import. Di S3 halaman ini akan mendekripsi "
                + ".nsp/.xci dengan prod.keys kamu sendiri dan memverifikasi build game, "
                + "dengan mode Load atau Unpack seperti di FoMT/AWL.\n\n"
                + "Untuk sekarang pemilih file di bawah cuma melaporkan pilihanmu.\n\n"
                + "Folder data: " + DataFolder.dir(this).getAbsolutePath());
        root.addView(info);

        Button game = new Button(this);
        game.setText("Pilih file game (.nsp / .xci)");
        game.setOnClickListener(v -> pick(PICK_GAME, "*/*"));
        root.addView(game, new LinearLayout.LayoutParams(
                ViewGroup.LayoutParams.MATCH_PARENT, ViewGroup.LayoutParams.WRAP_CONTENT));

        Button keys = new Button(this);
        keys.setText("Pilih prod.keys");
        keys.setOnClickListener(v -> pick(PICK_KEYS, "*/*"));
        root.addView(keys, new LinearLayout.LayoutParams(
                ViewGroup.LayoutParams.MATCH_PARENT, ViewGroup.LayoutParams.WRAP_CONTENT));

        status = new TextView(this);
        status.setTextSize(16);
        root.addView(status);

        setContentView(root);
    }

    private void pick(int requestCode, String mime) {
        Intent intent = new Intent(Intent.ACTION_OPEN_DOCUMENT);
        intent.addCategory(Intent.CATEGORY_OPENABLE);
        intent.setType(mime);
        startActivityForResult(intent, requestCode);
    }

    @Override
    protected void onActivityResult(int requestCode, int resultCode, Intent data) {
        super.onActivityResult(requestCode, resultCode, data);
        if (resultCode != RESULT_OK || data == null || data.getData() == null) {
            return;
        }
        Uri uri = data.getData();
        String kind = requestCode == PICK_GAME ? "File game" : "prod.keys";
        status.setText(kind + " dipilih: " + displayName(uri)
                + "\n(Importer beneran menyusul di S3.)");
    }

    private String displayName(Uri uri) {
        try (Cursor c = getContentResolver().query(
                uri, null, null, null, null)) {
            if (c != null && c.moveToFirst()) {
                int idx = c.getColumnIndex(OpenableColumns.DISPLAY_NAME);
                if (idx >= 0) return c.getString(idx);
            }
        } catch (Throwable ignored) {
        }
        return String.valueOf(uri);
    }
}
