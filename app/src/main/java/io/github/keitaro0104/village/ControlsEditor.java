package io.github.keitaro0104.village;

import android.app.Activity;
import android.os.Bundle;
import android.widget.LinearLayout;
import android.widget.TextView;

/**
 * Placeholder for the touch gamepad layout editor (in FoMT every on-screen
 * button can be dragged, including the "!" bug-mark button).
 */
public class ControlsEditor extends Activity {

    @Override
    protected void onCreate(Bundle savedInstanceState) {
        super.onCreate(savedInstanceState);
        LinearLayout root = new LinearLayout(this);
        root.setOrientation(LinearLayout.VERTICAL);
        root.setPadding(24, 16, 24, 16);
        TextView text = new TextView(this);
        text.setTextSize(16);
        text.setText("Editor kontrol (kerangka): nanti di sini semua tombol gamepad layar "
                + "bisa digeser posisinya dan disimpan, seperti ControlsEditor di FoMT.");
        root.addView(text);
        setContentView(root);
    }
}
