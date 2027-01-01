package org.vpod.classic;

import java.io.ByteArrayOutputStream;
import java.io.IOException;
import java.io.InputStream;
import java.nio.charset.StandardCharsets;
import java.util.Arrays;
import java.util.Locale;

/**
 * iCalendar (.ics) builder, validator and file-name rules. Mirrors the shared
 * firmware/poc/vpod-calendar.c helper so every platform accepts and writes the
 * same files. Pure Java, so the host test runs it without Android.
 */
final class VpodIcs {
    static final int MAX_BYTES = 8 * 1024 * 1024;
    static final int MAX_NAME = 120;
    static final String SYNCED_NAME = "vPod.ics";

    static final class Event {
        String uid;
        String summary;
        String location;
        String description;
        long startMs;
        long endMs;
        boolean allDay;
    }

    private VpodIcs() {}

    /** Read at most MAX_BYTES; a longer stream fails without buffering it all. */
    static byte[] readLimited(InputStream in) throws IOException {
        ByteArrayOutputStream out = new ByteArrayOutputStream();
        byte[] buf = new byte[32768];
        int n;
        while ((n = in.read(buf)) != -1) {
            if (out.size() + n > MAX_BYTES) {
                throw new IOException("The calendar file is too large.");
            }
            out.write(buf, 0, n);
        }
        return out.toByteArray();
    }

    /** iCalendar TEXT: backslash, semicolon, comma and newlines escaped. */
    static String escapeText(String s) {
        if (s == null) return "";
        StringBuilder out = new StringBuilder(s.length());
        for (int i = 0; i < s.length(); i++) {
            char c = s.charAt(i);
            if (c == '\\' || c == ';' || c == ',') {
                out.append('\\').append(c);
            } else if (c == '\r' || c == '\n') {
                if (c == '\r' && i + 1 < s.length() && s.charAt(i + 1) == '\n') i++;
                out.append("\\n");
            } else {
                out.append(c);
            }
        }
        return out.toString();
    }

    /** One folded content line at 74 octets, preserving UTF-8 characters. */
    static String line(String name, String value) {
        String src = value == null ? "" : value;
        StringBuilder out = new StringBuilder();
        out.append(name).append(':');
        int col = name.length() + 1;
        StringBuilder cur = new StringBuilder();
        for (int i = 0; i < src.length(); ) {
            int cp = src.codePointAt(i);
            String ch = new String(Character.toChars(cp));
            int blen = ch.getBytes(StandardCharsets.UTF_8).length;
            if (col + blen > 74) {
                out.append(cur).append("\r\n ");
                cur.setLength(0);
                col = 1;
            }
            cur.append(ch);
            col += blen;
            i += Character.charCount(cp);
        }
        out.append(cur).append("\r\n");
        return out.toString();
    }

    private static String stamp(long epochMs, String pattern) {
        java.text.SimpleDateFormat f = new java.text.SimpleDateFormat(pattern, Locale.ROOT);
        f.setTimeZone(java.util.TimeZone.getTimeZone("UTC"));
        return f.format(new java.util.Date(epochMs));
    }

    static String utcStamp(long epochMs) {
        return stamp(epochMs, "yyyyMMdd'T'HHmmss'Z'");
    }

    static String dateStamp(long epochMs) {
        return stamp(epochMs, "yyyyMMdd");
    }

    /** Build a VCALENDAR from events; nowMs is used for DTSTAMP. */
    static String buildCalendar(Iterable<Event> events, long nowMs) {
        StringBuilder out = new StringBuilder();
        out.append("BEGIN:VCALENDAR\r\nVERSION:2.0\r\n")
           .append("PRODID:-//vPod//Calendar Sync//EN\r\n")
           .append("CALSCALE:GREGORIAN\r\n");
        String now = utcStamp(nowMs);
        int count = 0;
        for (Event e : events) {
            if (e == null) continue;
            long start = e.startMs;
            long end = e.endMs;
            if (e.allDay) {
                if (end <= start) end = start + 86400_000L;
            } else {
                if (end <= start) end = start + 3600_000L;
            }
            String uid = e.uid;
            if (uid == null || uid.isEmpty()) {
                uid = "vpod-" + (start / 1000L) + "-" + (count + 1) + "@vpod";
            }
            out.append("BEGIN:VEVENT\r\n");
            out.append(line("UID", escapeText(uid)));
            out.append("DTSTAMP:").append(now).append("\r\n");
            if (e.allDay) {
                out.append("DTSTART;VALUE=DATE:").append(dateStamp(start)).append("\r\n");
                out.append("DTEND;VALUE=DATE:").append(dateStamp(end)).append("\r\n");
            } else {
                out.append("DTSTART:").append(utcStamp(start)).append("\r\n");
                out.append("DTEND:").append(utcStamp(end)).append("\r\n");
            }
            if (e.summary != null && !e.summary.isEmpty())
                out.append(line("SUMMARY", escapeText(e.summary)));
            if (e.location != null && !e.location.isEmpty())
                out.append(line("LOCATION", escapeText(e.location)));
            if (e.description != null && !e.description.isEmpty())
                out.append(line("DESCRIPTION", escapeText(e.description)));
            out.append("END:VEVENT\r\n");
            count++;
        }
        out.append("END:VCALENDAR\r\n");
        return out.toString();
    }

    /**
     * Validate an iCalendar file with the same rules as vpod_ics_valid.
     * Returns the event/todo count or throws IOException with a user message.
     */
    static int validate(byte[] data) throws IOException {
        if (data == null || data.length == 0) throw new IOException("The calendar file is empty.");
        if (data.length > MAX_BYTES) throw new IOException("The calendar file is too large.");
        for (byte b : data) {
            if (b == 0) throw new IOException("The calendar file is not text.");
        }
        String text = new String(data, StandardCharsets.UTF_8);
        int inCal = 0, sawCal = 0, sawEnd = 0, count = 0;
        int pos = 0, len = text.length();
        while (pos < len) {
            int end = text.indexOf('\n', pos);
            if (end < 0) end = len;
            int n = end - pos;
            if (n > 0 && text.charAt(end - 1) == '\r') n--;
            if (n > 0) {
                char first = text.charAt(pos);
                if (first != ' ' && first != '\t') {
                    String ln = text.substring(pos, pos + n);
                    if (ln.length() == 15 && ln.equalsIgnoreCase("BEGIN:VCALENDAR")) {
                        inCal = 1;
                        sawCal = 1;
                    } else if (ln.length() == 13 && ln.equalsIgnoreCase("END:VCALENDAR")) {
                        if (inCal == 0) throw new IOException("The calendar file is malformed.");
                        inCal = 0;
                        sawEnd = 1;
                    } else if (inCal != 0 && ln.length() == 12 && ln.equalsIgnoreCase("BEGIN:VEVENT")) {
                        count++;
                    } else if (inCal != 0 && ln.length() == 11 && ln.equalsIgnoreCase("BEGIN:VTODO")) {
                        count++;
                    }
                }
            }
            pos = end + 1;
        }
        if (sawCal == 0 || sawEnd == 0)
            throw new IOException("That file is not an iCalendar (.ics) file.");
        if (count == 0) throw new IOException("The calendar file has no events.");
        return count;
    }

    /** Safe .ics file name: no folder, no dot start, ASCII-only, <= 120 bytes. */
    static String safeName(String name) throws IOException {
        if (name == null) name = "";
        String base = name;
        for (int i = 0; i < name.length(); i++) {
            char c = name.charAt(i);
            if (c == '/' || c == '\\') base = name.substring(i + 1);
        }
        if (base.isEmpty()) throw new IOException("Choose an .ics calendar file.");
        if (!base.toLowerCase(Locale.ROOT).endsWith(".ics"))
            throw new IOException("Choose a calendar file that ends in .ics.");
        if (base.getBytes(StandardCharsets.UTF_8).length >= MAX_NAME)
            throw new IOException("That calendar file name is too long.");
        if (base.charAt(0) == '.')
            throw new IOException("That calendar file name cannot start with a dot.");
        byte[] raw = base.getBytes(StandardCharsets.UTF_8);
        StringBuilder out = new StringBuilder(raw.length);
        for (byte b : raw) {
            int c = b & 0xff;
            boolean ok = (c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z')
                    || (c >= '0' && c <= '9') || c == ' ' || c == '.' || c == '-'
                    || c == '_' || c == '(' || c == ')' || c == '&' || c == '\'';
            out.append(ok ? (char) c : '_');
        }
        String safe = out.toString();
        if (!safe.toLowerCase(Locale.ROOT).endsWith(".ics"))
            throw new IOException("Choose a calendar file that ends in .ics.");
        return safe;
    }

    /** True when name is already a safe .ics name. */
    static boolean isSafeName(String name) {
        try {
            return safeName(name).equals(name);
        } catch (IOException e) {
            return false;
        }
    }

    /** Test helper: list of names for assertions. */
    static String names(String... values) {
        return Arrays.toString(values);
    }
}
