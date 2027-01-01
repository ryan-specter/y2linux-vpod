// VpodCalendarSync.swift: sync the iPhone/iPad Calendar (EventKit) to the
// vPod drive's Calendars folder as iCalendar (.ics), and import a local .ics.
// The shared C calendar helper in firmware/poc/vpod-calendar.c builds,
// validates and writes the file; the guest is stopped while it writes.

#if canImport(UIKit) && os(iOS)
import UIKit
import EventKit
import UniformTypeIdentifiers

final class VpodCalendarController: NSObject, UIDocumentPickerDelegate {
    private let session: VpodSession
    private let drive: URL
    private let onRestart: () -> Void
    private weak var presenter: UIViewController?
    private let store = EKEventStore()

    init(session: VpodSession, drive: URL, onRestart: @escaping () -> Void) {
        self.session = session
        self.drive = drive
        self.onRestart = onRestart
    }

    func presentSync(from vc: UIViewController) {
        presenter = vc
        let loading = UIAlertController(title: "Calendars", message: "Reading Calendar…", preferredStyle: .alert)
        vc.present(loading, animated: true)
        requestAccess { [weak self] granted in
            guard let self else { return }
            guard granted else {
                loading.dismiss(animated: true) {
                    self.alert("No access to Calendar",
                               "Allow vPod to read Calendar in Settings › Privacy & Security › Calendars, then try again.")
                }
                return
            }
            DispatchQueue.global(qos: .userInitiated).async {
                let result = self.buildBuilder()
                DispatchQueue.main.async {
                    loading.dismiss(animated: true) {
                        switch result {
                        case .failure(let err):
                            self.alert("Could not read Calendar", err.message)
                        case .success(let built):
                            self.finishSync(builder: built.0, count: built.1)
                        }
                    }
                }
            }
        }
    }

    func presentImport(from vc: UIViewController) {
        presenter = vc
        let types = [UTType(filenameExtension: "ics") ?? .data]
        let p = UIDocumentPickerViewController(forOpeningContentTypes: types, asCopy: true)
        p.delegate = self
        p.allowsMultipleSelection = false
        vc.present(p, animated: true)
    }

    private func requestAccess(_ done: @escaping (Bool) -> Void) {
        if #available(iOS 17.0, *) {
            store.requestFullAccessToEvents { granted, _ in
                DispatchQueue.main.async { done(granted) }
            }
        } else {
            store.requestAccess(to: .event) { granted, _ in
                DispatchQueue.main.async { done(granted) }
            }
        }
    }

    private func buildBuilder() -> Result<(UnsafeMutableRawPointer, Int), CalendarError> {
        guard let builder = vpod_ios_ics_begin() else {
            return .failure(CalendarError(calendarErrorText()))
        }
        let cal = Calendar(identifier: .gregorian)
        let now = Date()
        guard let start = cal.date(byAdding: .year, value: -1, to: now),
              let end = cal.date(byAdding: .year, value: 2, to: now) else {
            vpod_ios_ics_free(builder)
            return .failure(CalendarError("Could not work out the calendar date range."))
        }
        let calendars = store.calendars(for: .event)
        guard !calendars.isEmpty else {
            vpod_ios_ics_free(builder)
            return .failure(CalendarError("There are no calendars on this device."))
        }
        let predicate = store.predicateForEvents(withStart: start, end: end, calendars: calendars)
        let events = store.events(matching: predicate)
        guard !events.isEmpty else {
            vpod_ios_ics_free(builder)
            return .failure(CalendarError("There are no events in Calendar in the next two years."))
        }
        var count = 0
        for event in events.sorted(by: { $0.startDate < $1.startDate }) {
            if count >= 5000 { break }
            let occ: Date = event.occurrenceDate ?? event.startDate ?? Date()
            let duration = event.endDate.timeIntervalSince(event.startDate)
            let evEnd = duration > 0 ? occ.addingTimeInterval(duration)
                                     : occ.addingTimeInterval(event.isAllDay ? 86400 : 3600)
            let baseUid = event.eventIdentifier ?? "event-\(count)"
            let uid = event.hasRecurrenceRules ? "\(baseUid)-\(Int(occ.timeIntervalSince1970))" : baseUid
            let rc = vpod_ios_ics_add(builder, uid, event.title ?? "", event.location ?? "",
                                      event.notes ?? "",
                                      Int64(occ.timeIntervalSince1970),
                                      Int64(evEnd.timeIntervalSince1970),
                                      event.isAllDay ? 1 : 0)
            if rc != 0 {
                vpod_ios_ics_free(builder)
                return .failure(CalendarError(calendarErrorText()))
            }
            count += 1
        }
        return .success((builder, count))
    }

    private func finishSync(builder: UnsafeMutableRawPointer, count: Int) {
        session.stopForInstall { [weak self] ok in
            guard let self else {
                vpod_ios_ics_free(builder)
                return
            }
            guard ok else {
                vpod_ios_ics_free(builder)
                self.alert("Could not sync calendars", "The guest is still stopping. Try again in a moment.")
                return
            }
            let drive = self.drive
            DispatchQueue.global(qos: .userInitiated).async {
                let rc = vpod_ios_ics_save(builder, drive.path, "vPod.ics")
                let why = calendarErrorText()
                vpod_ios_ics_free(builder)
                DispatchQueue.main.async {
                    if rc == 0 {
                        self.onRestart()
                        self.alert("Calendars synced", "\(count) event(s) copied to vPod's Calendars app.")
                    } else {
                        self.alert("Could not sync calendars", why.isEmpty ? "Could not write the calendar." : why)
                    }
                }
            }
        }
    }

    func documentPicker(_ controller: UIDocumentPickerViewController, didPickDocumentsAt urls: [URL]) {
        guard let url = urls.first else { return }
        session.stopForInstall { [weak self] ok in
            guard let self else { return }
            guard ok else {
                self.alert("Could not import calendar", "The guest is still stopping. Try again in a moment.")
                return
            }
            let drive = self.drive
            DispatchQueue.global(qos: .userInitiated).async {
                let tmp = FileManager.default.temporaryDirectory
                    .appendingPathComponent("vpod-cal-\(UUID().uuidString).ics")
                var saved = [CChar](repeating: 0, count: 256)
                var rc: Int32 = -1
                var why = ""
                do {
                    try? FileManager.default.removeItem(at: tmp)
                    try FileManager.default.copyItem(at: url, to: tmp)
                    rc = saved.withUnsafeMutableBufferPointer { buf in
                        vpod_ios_calendar_import(drive.path, tmp.path, buf.baseAddress, buf.count)
                    }
                    if rc != 0 { why = calendarErrorText() }
                } catch {
                    why = "Could not read that calendar file."
                }
                try? FileManager.default.removeItem(at: tmp)
                DispatchQueue.main.async {
                    if rc == 0 {
                        let name = String(cString: saved)
                        self.onRestart()
                        self.alert("Calendar imported", "\(name) is now in Calendars on the vPod drive.")
                    } else {
                        self.alert("Could not import calendar", why.isEmpty ? "That file is not a valid .ics calendar." : why)
                    }
                }
            }
        }
    }

    private func alert(_ title: String, _ text: String) {
        guard let p = presenter else { return }
        var top: UIViewController = p
        while let next = top.presentedViewController { top = next }
        let a = UIAlertController(title: title, message: text, preferredStyle: .alert)
        a.addAction(UIAlertAction(title: "OK", style: .default))
        top.present(a, animated: true)
    }
}

private struct CalendarError: Error {
    let message: String
    init(_ m: String) { message = m.isEmpty ? "Could not prepare the calendar." : m }
}

private func calendarErrorText() -> String {
    guard let p = vpod_ios_calendar_error() else { return "" }
    return String(cString: p)
}

#endif
