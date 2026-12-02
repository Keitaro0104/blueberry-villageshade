package io.github.keitaro0104.village;

import android.app.Activity;
import android.graphics.Color;
import android.os.Bundle;
import android.view.Gravity;
import android.widget.TextView;

import java.io.File;
import java.io.FileWriter;
import java.text.SimpleDateFormat;
import java.util.Date;
import java.util.Locale;

/**
 * Runs in its own :game process. S1/S4 placeholder: there is no runtime yet,
 * so this screen only proves the process split works and starts the nx.log
 * rotation the real runtime will keep using (nx.log for this run, the run
 * before it kept as nx.log.prev).
 */
public class GameActivity extends Activity {

    @Override
    protected void onCreate(Bundle savedInstanceState) {
        super.onCreate(savedInstanceState);

        File dir = DataFolder.dir(this);
        File log = new File(dir, "nx.log");
        File prev = new File(dir, "nx.log.prev");
        try {
            if (log.isFile()) {
                if (prev.exists()) prev.delete();
                log.renameTo(prev);
            }
            String stamp = new SimpleDateFormat("yyyy-MM-dd HH:mm:ss", Locale.US)
                    .format(new Date());
            try (FileWriter w = new FileWriter(log)) {
                w.write("nx.log started " + stamp
                        + " (GameActivity kerangka, belum ada runtime)\n");
            }
        } catch (Throwable ignored) {
            // logging must never block the screen
        }

        TextView text = new TextView(this);
        text.setText("Proses :game jalan.\n\nRuntime beneran belum ada — anak tangga S4/S5.\n"
                + "nx.log sesi ini sudah ditulis ke folder data.");
        text.setTextColor(Color.WHITE);
        text.setTextSize(18);
        text.setGravity(Gravity.CENTER);
        text.setBackgroundColor(Color.BLACK);
        setContentView(text);
    }
}
