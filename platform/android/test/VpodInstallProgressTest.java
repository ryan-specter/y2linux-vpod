package org.vpod.classic;

import java.util.ArrayList;
import java.util.List;

/** The install-progress contract's in-process half (docs/INSTALL-PROGRESS.md):
 * a Tracker reports the shared record fields — phase, whole-operation
 * percent inside the DOWNLOADING slice, byte counts and a rolling ETA —
 * and the formatters render "12.3 of 35.2 MB" and "2:41 remaining". */
public class VpodInstallProgressTest {
    private static void check(boolean ok, String what) {
        if (!ok) throw new AssertionError(what);
    }

    public static void main(String[] args) {
        List<String> seen = new ArrayList<>();
        List<int[]> numbers = new ArrayList<>();
        List<long[]> bytes = new ArrayList<>();
        VpodInstallProgress.Tracker tracker = new VpodInstallProgress.Tracker(
                (phase, percent, bytesDone, bytesTotal, etaSeconds) -> {
                    seen.add(phase);
                    numbers.add(new int[]{percent, etaSeconds});
                    bytes.add(new long[]{bytesDone, bytesTotal});
                });

        // No total: phase mark only, -1 fields.
        tracker.begin(-1);
        check(seen.get(0).equals("DOWNLOADING"), "phase is DOWNLOADING");
        check(numbers.get(0)[0] == 5, "no-total start sits at the slice start");
        check(bytes.get(0)[1] == -1, "no-total keeps total -1");

        // With a total: percent stays in the 5..55 slice, byte counts grow,
        // an ETA exists once two rate samples exist.
        long total = 12_000_000;
        tracker.begin(total);
        for (int i = 0; i < 60; i++) {
            tracker.chunk(200_000);
            try {
                Thread.sleep(5);
            } catch (InterruptedException ignored) {
            }
        }
        check(bytes.get(1)[1] == total, "total is the server's Content-Length");
        check(done(bytes) == 60 * 200_000L, "bytes done counts every chunk");
        int lastPct = numbers.get(numbers.size() - 1)[0];
        check(5 <= lastPct && lastPct <= 55, "percent stays in the DOWNLOADING slice: " + lastPct);
        check(numbers.get(numbers.size() - 1)[1] >= 0, "an ETA exists while data flows");

        // Checkpoint marks carry the fixed percent and no byte counts.
        tracker.mark("VERIFYING", 55);
        check(seen.get(seen.size() - 1).equals("VERIFYING"), "mark switches the phase");
        check(numbers.get(numbers.size() - 1)[0] == 55, "mark carries its percent");
        check(bytes.get(bytes.size() - 1)[0] == -1, "mark clears the byte counts");

        // Formatters.
        check(VpodInstallProgress.bytesText(12_897_280, 36_919_705)
                .equals("12.3 MB of 35.2 MB"), "bytesText: " + VpodInstallProgress.bytesText(12_897_280, 36_919_705));
        check(VpodInstallProgress.etaText(161).equals("2:41 remaining"), "etaText minutes");
        check(VpodInstallProgress.etaText(4400).equals("1:13:20 remaining"), "etaText hours");
        check(VpodInstallProgress.etaText(-1).isEmpty(), "unknown ETA is empty");
        check(VpodInstallProgress.bytesText(-1, -1).isEmpty(), "unknown bytes are empty");

        System.out.println("VpodInstallProgressTest: PASS");
    }

    private static long done(List<long[]> records) {
        return records.get(records.size() - 1)[0];
    }
}
