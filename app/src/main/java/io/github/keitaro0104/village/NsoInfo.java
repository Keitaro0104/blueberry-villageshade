package io.github.keitaro0104.village;

import java.io.File;
import java.io.FileInputStream;
import java.io.InputStream;

/**
 * The one fact the whole port is keyed on: an NSO's build ID. It sits in the
 * NSO0 header at offset 0x40, 32 bytes of which the first 20 are the digest.
 * RavenXior's ports accept exactly one build per game; ours does the same.
 *
 * The expected value below is the build ID of the owner's own Village in the
 * Shade dump (title 0100254027E50000) — a fact about that dump, recorded in
 * the study notes; it is not game content.
 */
public final class NsoInfo {

    public static final String EXPECTED_MAIN_BUILD_ID =
            "4c36bd67effc6f7a51f6fb85715c60b69c4cd0db0";

    private NsoInfo() {}

    /** Reads the build ID from an NSO file, or null when it is not an NSO. */
    public static String buildId(File nso) {
        try (InputStream in = new FileInputStream(nso)) {
            return buildId(in);
        } catch (Throwable e) {
            return null;
        }
    }

    public static String buildId(InputStream in) {
        try {
            byte[] header = new byte[0x60];
            int read = 0;
            while (read < header.length) {
                int n = in.read(header, read, header.length - read);
                if (n < 0) return null;
                read += n;
            }
            if (header[0] != 'N' || header[1] != 'S'
                    || header[2] != 'O' || header[3] != '0') {
                return null;
            }
            StringBuilder sb = new StringBuilder();
            for (int i = 0; i < 20; i++) {
                sb.append(String.format("%02x", header[0x40 + i] & 0xff));
            }
            return sb.toString();
        } catch (Throwable e) {
            return null;
        }
    }

    public static boolean matchesExpected(String buildId) {
        return EXPECTED_MAIN_BUILD_ID.equals(buildId);
    }
}
