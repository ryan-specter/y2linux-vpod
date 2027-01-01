package org.vpod.classic;

import java.io.ByteArrayInputStream;
import java.io.IOException;
import java.nio.charset.StandardCharsets;
import java.util.ArrayList;
import java.util.Arrays;
import java.util.List;

/** Host check of the Java iCalendar helper; run with test-ics.sh. */
public final class VpodIcsTest {
    private static void check(boolean ok, String what) {
        if (!ok) throw new AssertionError(what);
    }

    private static void expectFail(String data, String needle) {
        try {
            VpodIcs.validate(data.getBytes(StandardCharsets.UTF_8));
            throw new AssertionError("expected failure: " + needle);
        } catch (IOException e) {
            check(e.getMessage().contains(needle), "wrong error: " + e.getMessage());
        }
    }

    private static int lineBytes(String line) {
        return line.getBytes(StandardCharsets.UTF_8).length;
    }

    public static void main(String[] args) throws IOException {
        // Build a timed event and an all-day event; validate with the shared rules.
        VpodIcs.Event timed = new VpodIcs.Event();
        timed.uid = "ev-1";
        timed.summary = "Lunch, with; friends\\team";
        timed.location = "Cafe";
        timed.description = "Line 1\nLine 2";
        timed.startMs = 1790000000000L; // 2026-09-21T14:13:20Z
        timed.endMs = timed.startMs + 3600_000L;
        VpodIcs.Event allDay = new VpodIcs.Event();
        allDay.summary = "Holiday";
        allDay.startMs = 1790035200000L; // 2026-09-22T00:00:00Z
        allDay.allDay = true;
        List<VpodIcs.Event> list = new ArrayList<>(Arrays.asList(timed, allDay));
        String ics = VpodIcs.buildCalendar(list, timed.startMs);
        check(ics.startsWith("BEGIN:VCALENDAR\r\nVERSION:2.0\r\n"), "calendar header");
        check(ics.endsWith("END:VCALENDAR\r\n"), "calendar footer");
        check(VpodIcs.validate(ics.getBytes(StandardCharsets.UTF_8)) == 2, "two events valid");
        check(ics.contains("DTSTART:20260921T141320Z\r\n"), "timed UTC start");
        check(ics.contains("DTEND:20260921T151320Z\r\n"), "timed UTC end");
        check(ics.contains("SUMMARY:Lunch\\, with\\; friends\\\\team\r\n"), "summary escaped");
        check(ics.contains("DESCRIPTION:Line 1\\nLine 2\r\n"), "description newline escaped");
        check(ics.contains("DTSTART;VALUE=DATE:20260922\r\n"), "all-day date start");
        check(ics.contains("DTEND;VALUE=DATE:20260923\r\n"), "all-day default next day");
        check(ics.contains("UID:vpod-1790035200-2@vpod\r\n"), "generated uid");
        check(VpodIcs.escapeText("a\\b;c,d\r\ne") .equals("a\\\\b\\;c\\,d\\ne"), "escape helper");

        // Long UTF-8 text folds at 74 octets and stays valid.
        VpodIcs.Event longEv = new VpodIcs.Event();
        longEv.uid = "long";
        StringBuilder sb = new StringBuilder();
        for (int i = 0; i < 40; i++) sb.append("Wörld ");
        longEv.summary = sb.toString();
        longEv.startMs = timed.startMs;
        longEv.endMs = timed.startMs - 1; // default one hour
        String folded = VpodIcs.buildCalendar(Arrays.asList(longEv), timed.startMs);
        for (String ln : folded.split("\r\n", -1)) {
            check(lineBytes(ln) <= 74, "line over 74 octets: " + lineBytes(ln));
        }
        check(VpodIcs.validate(folded.getBytes(StandardCharsets.UTF_8)) == 1, "folded valid");
        check(folded.contains("\r\n "), "folded continuation");
        check(!folded.contains("W\ufffd"), "no broken UTF-8 in folded line");

        // File names follow the shared rules.
        check(VpodIcs.safeName("folder/Trip.ics").equals("Trip.ics"), "strip folder");
        check(VpodIcs.safeName("My:Bad?.ics").equals("My_Bad_.ics"), "replace unsafe");
        check(VpodIcs.safeName("é.ics").equals("__.ics"), "non-ASCII bytes become underscores");
        check(VpodIcs.isSafeName("Trip 1 (a&b)'s.ics"), "safe name accepted");
        String[][] badNames = {
                { "", "Choose an .ics" },
                { "cal.txt", "ends in .ics" },
                { ".hidden.ics", "start with a dot" },
                { "C:\\dir\\.ics", "start with a dot" },
        };
        for (String[] bad : badNames) {
            try {
                VpodIcs.safeName(bad[0]);
                throw new AssertionError("bad name accepted: " + bad[0]);
            } catch (IOException e) {
                check(e.getMessage().contains(bad[1]), "name error: " + e.getMessage());
            }
        }
        StringBuilder huge = new StringBuilder();
        for (int i = 0; i < 130; i++) huge.append('a');
        huge.append(".ics");
        try {
            VpodIcs.safeName(huge.toString());
            throw new AssertionError("long name accepted");
        } catch (IOException e) {
            check(e.getMessage().contains("too long"), "long name error");
        }

        // Validation mirrors vpod_ics_valid.
        expectFail("", "empty");
        expectFail("BEGIN:VCALENDAR\r\nEND:VCALENDAR\r\n", "no events");
        expectFail("BEGIN:VCALENDAR\r\nBEGIN:VEVENT\r\nEND:VEVENT\r\n", "iCalendar");
        expectFail("END:VCALENDAR\r\n", "malformed");
        try {
            VpodIcs.validate(("BEGIN:VCALENDAR\0END:VCALENDAR").getBytes(StandardCharsets.UTF_8));
            throw new AssertionError("NUL accepted");
        } catch (IOException e) {
            check(e.getMessage().contains("not text"), "NUL error");
        }
        String todo = "begin:vcalendar\r\nbegin:vtodo\r\nuid:1\r\nend:vtodo\r\nend:vcalendar\r\n";
        check(VpodIcs.validate(todo.getBytes(StandardCharsets.UTF_8)) == 1, "VTODO and case");
        String foldedHeader = "BEGIN:VCALENDAR\r\nBEGIN:VEVENT\r\nX:y\r\n z\r\nEND:VEVENT\r\nEND:VCALENDAR\r\n";
        check(VpodIcs.validate(foldedHeader.getBytes(StandardCharsets.UTF_8)) == 1, "folded line ignored");

        // Limited stream read.
        check(new String(VpodIcs.readLimited(new ByteArrayInputStream("abc".getBytes())), "UTF-8").equals("abc"),
                "read small");
        byte[] over = new byte[VpodIcs.MAX_BYTES + 1];
        try {
            VpodIcs.readLimited(new ByteArrayInputStream(over));
            throw new AssertionError("oversize accepted");
        } catch (IOException e) {
            check(e.getMessage().contains("too large"), "oversize error");
        }
        System.out.println("PASS ics");
    }
}
