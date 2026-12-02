package io.github.keitaro0104.village;

import java.io.File;
import java.io.FileWriter;
import java.nio.charset.StandardCharsets;
import java.nio.file.Files;
import java.util.LinkedHashMap;
import java.util.Map;

/**
 * The launcher's half of the file contract: the launcher writes config.txt,
 * the runtime will read it at Play (S4+). Keys are NX_* like the reference
 * apps. A hand-edited config wins: launcher_last.txt holds the exact text the
 * launcher last wrote, and if config.txt no longer matches it at startup,
 * the file on disk is adopted as-is instead of being overwritten.
 */
public final class Config {

    public static final class Opt {
        public final String key;
        public final String label;
        public final String tab;
        public final String[] values;
        public final String[] valueLabels;

        Opt(String tab, String key, String label, String[] values, String[] valueLabels) {
            this.tab = tab;
            this.key = key;
            this.label = label;
            this.values = values;
            this.valueLabels = valueLabels;
        }
    }

    public static final Opt[] OPTS = {
            new Opt("Game", "NX_FPS_LIMIT", "Batas fps",
                    new String[]{"0", "30", "60"},
                    new String[]{"Ikuti game", "30", "60"}),
            new Opt("Game", "NX_TOUCH_GAMEPAD", "Gamepad layar",
                    new String[]{"on", "off"},
                    new String[]{"Tampil", "Sembunyi"}),
            new Opt("Tampilan", "NX_RES_SCALE", "Skala resolusi",
                    new String[]{"100", "75", "50"},
                    new String[]{"100%", "75%", "50%"}),
            new Opt("Tampilan", "NX_AA", "Anti-aliasing",
                    new String[]{"off", "fxaa"},
                    new String[]{"Mati", "FXAA"}),
            new Opt("RAM", "NX_FAKE_HEAP", "Memori terlihat oleh game",
                    new String[]{"3200", "2700", "2300"},
                    new String[]{"3,2 GB (seperti Switch)", "2,7 GB", "2,3 GB (hemat RAM)"}),
    };

    private final Map<String, Integer> choice = new LinkedHashMap<>();

    private Config() {
        for (Opt o : OPTS) {
            choice.put(o.key, 0);
        }
    }

    public int get(Opt o) {
        return choice.get(o.key);
    }

    public void cycle(Opt o) {
        choice.put(o.key, (choice.get(o.key) + 1) % o.values.length);
    }

    public String render() {
        StringBuilder sb = new StringBuilder();
        sb.append("# Village in the Shade - config\n");
        sb.append("# Ditulis launcher; edit tangan juga boleh, launcher tidak menimpa.\n");
        for (Opt o : OPTS) {
            sb.append(o.key).append('=').append(o.values[choice.get(o.key)]).append('\n');
        }
        return sb.toString();
    }

    /** Loads config.txt; a file that differs from launcher_last.txt is a hand edit and wins. */
    public static Config load(File dir) {
        Config cfg = new Config();
        File file = new File(dir, "config.txt");
        File last = new File(dir, "launcher_last.txt");
        try {
            if (file.isFile()) {
                String text = new String(Files.readAllBytes(file.toPath()),
                        StandardCharsets.UTF_8);
                cfg.apply(text);
                String lastText = last.isFile()
                        ? new String(Files.readAllBytes(last.toPath()), StandardCharsets.UTF_8)
                        : null;
                if (!text.equals(lastText)) {
                    // Hand edit (or first sight of this file): adopt it as the new baseline.
                    write(last, text);
                }
            }
        } catch (Throwable ignored) {
            // a broken config must never block the launcher; defaults apply
        }
        return cfg;
    }

    private void apply(String text) {
        for (String line : text.split("\n")) {
            int eq = line.indexOf('=');
            if (eq <= 0) continue;
            String key = line.substring(0, eq).trim();
            String value = line.substring(eq + 1).trim();
            for (Opt o : OPTS) {
                if (o.key.equals(key)) {
                    for (int i = 0; i < o.values.length; i++) {
                        if (o.values[i].equals(value)) {
                            choice.put(key, i);
                        }
                    }
                }
            }
        }
    }

    public void save(File dir) {
        String text = render();
        write(new File(dir, "config.txt"), text);
        write(new File(dir, "launcher_last.txt"), text);
    }

    private static void write(File file, String text) {
        try (FileWriter w = new FileWriter(file)) {
            w.write(text);
        } catch (Throwable ignored) {
            // best effort; the UI reports the folder it writes to
        }
    }
}
