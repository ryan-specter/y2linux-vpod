package org.vpod.classic;

import android.content.ContentResolver;
import android.database.Cursor;
import android.provider.CalendarContract;

import java.io.IOException;
import java.util.ArrayList;
import java.util.List;

/**
 * Read the phone's Calendar (CalendarContract.Instances) and build an .ics
 * with the shared VpodIcs rules. Needs READ_CALENDAR; call off the main thread.
 */
final class VpodCalendar {
    static final long RANGE_BACK_MS = 365L * 86400L * 1000L;
    static final long RANGE_FORWARD_MS = 2L * 365L * 86400L * 1000L;
    static final int MAX_EVENTS = 5000;

    private VpodCalendar() {}

    static String build(ContentResolver cr) throws IOException {
        long now = System.currentTimeMillis();
        String[] projection = {
                CalendarContract.Instances.EVENT_ID,
                CalendarContract.Instances.TITLE,
                CalendarContract.Instances.EVENT_LOCATION,
                CalendarContract.Instances.DESCRIPTION,
                CalendarContract.Instances.BEGIN,
                CalendarContract.Instances.END,
                CalendarContract.Instances.ALL_DAY,
        };
        List<VpodIcs.Event> events = new ArrayList<>();
        Cursor c = null;
        try {
            c = CalendarContract.Instances.query(cr, projection,
                    now - RANGE_BACK_MS, now + RANGE_FORWARD_MS);
            if (c == null) throw new IOException("There are no calendars on this device.");
            int iId = c.getColumnIndexOrThrow(CalendarContract.Instances.EVENT_ID);
            int iTitle = c.getColumnIndexOrThrow(CalendarContract.Instances.TITLE);
            int iLoc = c.getColumnIndexOrThrow(CalendarContract.Instances.EVENT_LOCATION);
            int iDesc = c.getColumnIndexOrThrow(CalendarContract.Instances.DESCRIPTION);
            int iBegin = c.getColumnIndexOrThrow(CalendarContract.Instances.BEGIN);
            int iEnd = c.getColumnIndexOrThrow(CalendarContract.Instances.END);
            int iAllDay = c.getColumnIndexOrThrow(CalendarContract.Instances.ALL_DAY);
            while (c.moveToNext() && events.size() < MAX_EVENTS) {
                long begin = c.getLong(iBegin);
                long end = c.getLong(iEnd);
                VpodIcs.Event e = new VpodIcs.Event();
                e.uid = c.getLong(iId) + "_" + begin + "@vpod";
                e.summary = str(c, iTitle);
                e.location = str(c, iLoc);
                e.description = str(c, iDesc);
                e.startMs = begin;
                e.endMs = end;
                e.allDay = c.getInt(iAllDay) != 0;
                events.add(e);
            }
        } catch (SecurityException e) {
            throw new IOException("Allow vPod to read Calendar, then try again.");
        } finally {
            if (c != null) c.close();
        }
        if (events.isEmpty())
            throw new IOException("There are no events in Calendar in the next two years.");
        return VpodIcs.buildCalendar(events, now);
    }

    private static String str(Cursor c, int col) {
        if (c.isNull(col)) return "";
        String s = c.getString(col);
        return s == null ? "" : s;
    }
}
