package io.github.keitaro0104.village;

import android.app.Activity;
import android.content.Intent;
import android.os.Bundle;
import android.widget.Button;
import android.widget.LinearLayout;
import android.widget.TextView;

/**
 * Runs in its own :relaunch process, excluded from Recents. RavenXior uses it
 * as the clean-restart bridge when the config or the app itself changes;
 * S1 only proves the process exists and can hand control back to the launcher.
 */
public class RelaunchActivity extends Activity {

    @Override
    protected void onCreate(Bundle savedInstanceState) {
        super.onCreate(savedInstanceState);
        LinearLayout root = new LinearLayout(this);
        root.setOrientation(LinearLayout.VERTICAL);
        root.setPadding(24, 16, 24, 16);

        TextView text = new TextView(this);
        text.setTextSize(16);
        text.setText("Proses :relaunch jalan. Nanti ini jembatan restart bersih "
                + "setelah ganti config atau update aplikasi.");
        root.addView(text);

        Button back = new Button(this);
        back.setText("Kembali ke Launcher");
        back.setOnClickListener(v -> {
            Intent intent = new Intent(this, Launcher.class);
            intent.addFlags(Intent.FLAG_ACTIVITY_NEW_TASK
                    | Intent.FLAG_ACTIVITY_CLEAR_TOP);
            startActivity(intent);
            finish();
        });
        root.addView(back);

        setContentView(root);
    }
}
