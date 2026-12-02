package io.github.keitaro0104.village;

import java.io.File;
import java.io.FileInputStream;
import java.io.FileOutputStream;
import java.io.IOException;
import java.io.OutputStreamWriter;
import java.io.Writer;
import java.nio.charset.StandardCharsets;
import java.util.Date;

/**
 * The one-time Prepare step, mirroring the reference launchers: the first
 * time Play runs (and again whenever the game files change), the exefs files
 * are inventoried and a marker is written to spirv/import.txt. Later runs
 * compare the marker's fingerprint against the files on disk and skip the
 * step when nothing changed. The real runtime (S5+) will hang its shader
 * preparation on this same marker.
 */
final class Prepare {

    private Prepare() {
    }

    static final String[] FILES = {"main", "sdk", "rtld", "main.npdm"};

    static File marker(File dataDir) {
        return new File(dataDir, "spirv/import.txt");
    }

    /** One line per exefs file: name=size/buildId, or name=missing. */
    static String fingerprint(File dataDir) {
        StringBuilder sb = new StringBuilder();
        File exefs = new File(dataDir, "exefs");
        for (String name : FILES) {
            File f = new File(exefs, name);
            sb.append(name).append('=');
            if (!f.isFile()) {
                sb.append("missing");
            } else {
                sb.append(f.length());
                if (!name.endsWith(".npdm")) {
                    String id = NsoInfo.buildId(f);
                    sb.append('/').append(id == null ? "?" : id);
                }
            }
            sb.append('\n');
        }
        return sb.toString();
    }

    static boolean needsPrepare(File dataDir) {
        File m = marker(dataDir);
        if (!m.isFile()) {
            return true;
        }
        try {
            return !readAll(m).contains(fingerprint(dataDir));
        } catch (Throwable e) {
            return true;
        }
    }

    /** Inventories the files into the log and writes the marker. */
    static void run(File dataDir, StringBuilder log) throws IOException {
        File exefs = new File(dataDir, "exefs");
        for (String name : FILES) {
            File f = new File(exefs, name);
            log.append("  prepare: ").append(name).append(" - ");
            if (!f.isFile()) {
                log.append("tidak ada\n");
                continue;
            }
            log.append(f.length()).append(" byte");
            if (!name.endsWith(".npdm")) {
                String id = NsoInfo.buildId(f);
                if (id != null) {
                    log.append(", build ").append(id, 0, 8).append("...");
                }
            }
            log.append('\n');
        }
        File m = marker(dataDir);
        m.getParentFile().mkdirs();
        try (Writer w = new OutputStreamWriter(new FileOutputStream(m),
                StandardCharsets.UTF_8)) {
            w.write("# Village in the Shade - Prepare marker\n");
            w.write("Dibuat: " + new Date() + "\n");
            w.write(fingerprint(dataDir));
        }
    }

    private static String readAll(File f) throws IOException {
        try (FileInputStream in = new FileInputStream(f)) {
            byte[] buf = new byte[(int) Math.min(f.length(), 65536)];
            int off = 0;
            int n;
            while (off < buf.length && (n = in.read(buf, off, buf.length - off)) > 0) {
                off += n;
            }
            return new String(buf, 0, off, StandardCharsets.UTF_8);
        }
    }
}
