// HostPower.swift: keep the guest's runner and its idle display alive while
// macOS would otherwise nap the app or sleep the display.
//
// The iPod Classic's idle state is the guest's own frame (backlight off, its
// status/time screen on the transflective LCD). A Mac has no transflective
// panel: the guest's frame is on the app's LCD view. App Nap or idle display
// sleep would suspend the runner or blank the display before the guest's own
// idle timer has drawn that screen, so a running guest holds an activity:
// no App Nap and no idle system sleep; while the guest is playing, no idle
// display sleep either, so the idle screen stays on screen until the person
// touches the Mac or the iPod.

import Foundation

final class HostPower {
    private var activity: NSObjectProtocol?
    private var running = false
    private var playing = false

    /// Update the assertion from the bridge's state. Safe to call often: the
    /// assertion is only replaced when the wanted options change.
    func update(running: Bool, playing: Bool) {
        guard running != self.running || playing != self.playing else { return }
        self.running = running
        self.playing = playing
        end()
        guard running else { return }
        var options: ProcessInfo.ActivityOptions = [.userInitiated, .idleSystemSleepDisabled]
        if playing { options.insert(.idleDisplaySleepDisabled) }
        activity = ProcessInfo.processInfo.beginActivity(
            options: options,
            reason: playing
                ? "vPod guest is playing; keep the runner and its idle display awake"
                : "vPod guest is running; keep the runner awake")
    }

    /// End the assertion (app termination, or the guest stopped).
    func end() {
        if let activity {
            ProcessInfo.processInfo.endActivity(activity)
            self.activity = nil
        }
    }

    deinit { end() }
}
