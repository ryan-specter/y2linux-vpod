// CalendarSync.swift: copy the Mac's Calendar events to the virtual iPod's
// Calendars folder as iCalendar (.ics), and import a local .ics file.
//
// The guest's Calendars app reads Calendars/*.ics on the drive. The synced
// file is always Calendars/vPod.ics so a new sync replaces the last one;
// imported files keep their own names. All files are checked and written by
// vpod-drive-ctl with the guest stopped.

import Cocoa
import EventKit
import UniformTypeIdentifiers

enum CalendarSyncResult {
    case success(String)
    case failure(String)
}

final class VpodCalendarSync {
    static let syncedName = "vPod.ics"

    private static let store = EKEventStore()

    /// Ask for Calendar access, then build an .ics of events near today:
    /// one year back to two years ahead, at most 5000 entries.
    static func buildICS(completion: @escaping (CalendarSyncResult) -> Void) {
        requestAccess { granted in
            guard granted else {
                completion(.failure("Allow vPod to read Calendar in System Settings › Privacy & Security › Calendars, then try again."))
                return
            }
            DispatchQueue.global(qos: .userInitiated).async {
                let cal = Calendar(identifier: .gregorian)
                let now = Date()
                guard let start = cal.date(byAdding: .year, value: -1, to: now),
                      let end = cal.date(byAdding: .year, value: 2, to: now) else {
                    completion(.failure("Could not work out the calendar date range."))
                    return
                }
                let calendars = store.calendars(for: .event)
                guard !calendars.isEmpty else {
                    completion(.failure("There are no calendars on this Mac."))
                    return
                }
                let predicate = store.predicateForEvents(withStart: start, end: end, calendars: calendars)
                let events = store.events(matching: predicate)
                guard !events.isEmpty else {
                    completion(.failure("There are no events in Calendar in the next two years."))
                    return
                }
                let sorted = events.sorted { $0.startDate < $1.startDate }
                var text = "BEGIN:VCALENDAR\r\nVERSION:2.0\r\nPRODID:-//vPod//Calendar Sync//EN\r\nCALSCALE:GREGORIAN\r\n"
                var count = 0
                for event in sorted {
                    if count >= 5000 { break }
                    // A recurring event comes back as its occurrence; use that
                    // date with the event's own duration.
                    let occStart: Date = event.occurrenceDate ?? event.startDate ?? Date()
                    let duration = event.endDate.timeIntervalSince(event.startDate)
                    let endDate = duration > 0 ? occStart.addingTimeInterval(duration)
                                               : occStart.addingTimeInterval(event.isAllDay ? 86400 : 3600)
                    let baseUid = event.eventIdentifier ?? "event-\(count)"
                    let uid = event.hasRecurrenceRules ? "\(baseUid)-\(Int(occStart.timeIntervalSince1970))" : baseUid
                    text += "BEGIN:VEVENT\r\n"
                    text += line("UID", escapeText(uid))
                    text += line("DTSTAMP", utcStamp(Date()))
                    if event.isAllDay {
                        text += "DTSTART;VALUE=DATE:\(dayStamp(occStart))\r\n"
                        text += "DTEND;VALUE=DATE:\(dayStamp(endDate))\r\n"
                    } else {
                        text += "DTSTART:\(utcStamp(occStart))\r\n"
                        text += "DTEND:\(utcStamp(endDate))\r\n"
                    }
                    if let title = event.title, !title.isEmpty {
                        text += line("SUMMARY", escapeText(title))
                    }
                    if let loc = event.location, !loc.isEmpty {
                        text += line("LOCATION", escapeText(loc))
                    }
                    if let notes = event.notes, !notes.isEmpty {
                        text += line("DESCRIPTION", escapeText(notes))
                    }
                    text += "END:VEVENT\r\n"
                    count += 1
                }
                text += "END:VCALENDAR\r\n"
                completion(.success(text))
            }
        }
    }

    private static func requestAccess(_ done: @escaping (Bool) -> Void) {
        if #available(macOS 14.0, *) {
            store.requestFullAccessToEvents { granted, _ in
                DispatchQueue.main.async { done(granted) }
            }
        } else {
            store.requestAccess(to: .event) { granted, _ in
                DispatchQueue.main.async { done(granted) }
            }
        }
    }

    /// Write iCalendar TEXT: backslash, semicolon, comma and newlines escaped.
    static func escapeText(_ s: String) -> String {
        var out = ""
        for ch in s {
            switch ch {
            case "\\": out += "\\\\"
            case ";": out += "\\;"
            case ",": out += "\\,"
            case "\r\n", "\n", "\r": out += "\\n"
            default: out.append(ch)
            }
        }
        return out
    }

    /// One folded content line (RFC 5545: at most 75 octets per line).
    static func line(_ name: String, _ value: String) -> String {
        let raw = Array((name + ":" + value).utf8)
        if raw.count <= 73 { return String(decoding: raw, as: UTF8.self) + "\r\n" }
        var out = ""
        var i = 0
        var first = true
        while i < raw.count {
            let limit = first ? 73 : 72
            var end = min(i + limit, raw.count)
            while end < raw.count && (raw[end] & 0xC0) == 0x80 { end -= 1 }
            if end <= i { end = min(i + limit, raw.count) }
            let chunk = String(decoding: raw[i..<end], as: UTF8.self)
            out += (first ? "" : " ") + chunk + "\r\n"
            i = end
            first = false
        }
        return out
    }

    private static func utcStamp(_ date: Date) -> String {
        var cal = Calendar(identifier: .gregorian)
        cal.timeZone = TimeZone(secondsFromGMT: 0)!
        let c = cal.dateComponents([.year, .month, .day, .hour, .minute, .second], from: date)
        return String(format: "%04d%02d%02dT%02d%02d%02dZ",
                      c.year ?? 1970, c.month ?? 1, c.day ?? 1,
                      c.hour ?? 0, c.minute ?? 0, c.second ?? 0)
    }

    private static func dayStamp(_ date: Date) -> String {
        // All-day events use their calendar day (not the UTC-shifted day).
        let c = Calendar(identifier: .gregorian).dateComponents([.year, .month, .day], from: date)
        return String(format: "%04d%02d%02d", c.year ?? 1970, c.month ?? 1, c.day ?? 1)
    }
}
