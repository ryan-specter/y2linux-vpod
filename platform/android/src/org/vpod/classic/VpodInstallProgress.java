package org.vpod.classic;

/**
 * Shared install-progress contract, in-process half (docs/INSTALL-PROGRESS.md).
 *
 * The desktop hosts get progress from vpod-install-ctl through
 * VPOD_PROGRESS_FILE records; Android runs the install in-process, so the
 * bridge reports the same fields — phase, whole-operation percent, bytes
 * done/total and a rolling-window ETA — straight to a listener. The field
 * meanings, percent slices and rendering duties ("12.3 of 35.2 MB ·
 * 2:41 remaining", never an indeterminate spinner where a number exists)
 * are the contract's and are shared verbatim.
 */
public final class VpodInstallProgress {
    /** One record of the contract, delivered on the install thread. */
    public interface Listener {
        void onProgress(String phase, int percent, long bytesDone,
                        long bytesTotal, int etaSeconds);
    }

    /** Counts one download's bytes into the contract's DOWNLOADING slice
     * (5..55, like the desktop tools) and computes the ETA. */
    public static final class Tracker {
        private static final int SLICE_START = 5;
        private static final int SLICE_SPAN = 50;
        private static final long WINDOW_NANOS = 3_000_000_000L;

        private final Listener listener;
        private String phase = "DOWNLOADING";
        private long done;
        private long total = -1;
        private long windowStartNanos;
        private long windowStartDone;

        public Tracker(Listener listener) {
            this.listener = listener;
        }

        /** Announce the transfer with the server's byte total (or -1). */
        public void begin(long total) {
            this.total = total;
            done = 0;
            windowStartNanos = System.nanoTime();
            windowStartDone = 0;
            emit(total < 0 ? SLICE_START : SLICE_START, -1);
        }

        /** Count one read of n bytes and report the new record. */
        public void chunk(int n) {
            done += n;
            long now = System.nanoTime();
            int eta = -1;
            if (total > 0 && now - windowStartNanos > 0) {
                long rate = (done - windowStartDone) * 1_000_000_000L / (now - windowStartNanos);
                if (rate > 0) eta = (int) ((total - done) / rate);
            }
            if (now - windowStartNanos >= WINDOW_NANOS) {
                windowStartNanos = now;
                windowStartDone = done;
            }
            emit(total > 0
                    ? SLICE_START + (int) Math.min(SLICE_SPAN, SLICE_SPAN * done / total)
                    : SLICE_START + 5, eta);
        }

        /** Hand over to a fixed checkpoint phase (VERIFYING, STAGED, …). */
        public void mark(String nextPhase, int percent) {
            phase = nextPhase;
            listener.onProgress(phase, percent, -1, -1, -1);
        }

        private void emit(int percent, int eta) {
            listener.onProgress(phase, percent, done, total, eta);
        }
    }

    /** "12.3 of 35.2 MB", or "" when the record carries no byte counts. */
    public static String bytesText(long done, long total) {
        if (total >= 0 && done >= 0) return mb(done) + " of " + mb(total);
        if (done >= 0) return mb(done);
        return "";
    }

    /** "2:41 remaining" (hours as h:mm:ss), or "" when unknown. */
    public static String etaText(int etaSeconds) {
        if (etaSeconds < 0) return "";
        int h = etaSeconds / 3600, m = (etaSeconds % 3600) / 60, s = etaSeconds % 60;
        return (h > 0 ? String.format("%d:%02d:%02d", h, m, s)
                      : String.format("%d:%02d", m, s)) + " remaining";
    }

    private static String mb(long v) {
        double value = v / 1048576.0;
        return v >= 104857600L
                ? String.format("%.0f MB", value) : String.format("%.1f MB", value);
    }

    private VpodInstallProgress() {}
}
