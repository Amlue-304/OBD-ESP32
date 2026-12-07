import Foundation

/// Visual theme state only. Never represents measured HighRev engagement or sends vehicle commands.
struct RetroHighRevMode {
    enum Phase: Equatable { case normal, flashing, active }
    private(set) var phase: Phase = .normal
    private(set) var flashStarted: Double?
    private var aboveSince: Double?
    private var belowSince: Double?
    private var context: Bool?
    private var lastUpdate: Double?
    private var configuredThreshold = 5000.0
    static let flashDuration = 3.0

    static func threshold(_ requested: Int) -> Double {
        [4000, 5000, 6000].contains(requested) ? Double(requested) : 5000
    }

    mutating func update(sample: RetroReadoutSample, now: Double, enabled: Bool, threshold: Int) {
        guard now.isFinite else { reset(); return }
        let boundary = Self.threshold(threshold)
        if context != sample.isDemo || configuredThreshold != boundary ||
            lastUpdate.map({ now < $0 || now - $0 > 1.5 }) == true {
            reset()
        }
        context = sample.isDemo
        configuredThreshold = boundary
        lastUpdate = now
        guard enabled, let rpm = sample.value, rpm.isFinite, (0...16383.75).contains(rpm),
              let timestamp = sample.time, timestamp.isFinite, now >= timestamp,
              sample.maximumAge.isFinite, sample.maximumAge > 0, now - timestamp <= sample.maximumAge else {
            clearVisualState(); return
        }
        switch phase {
        case .normal:
            belowSince = nil
            if rpm >= boundary {
                if aboveSince == nil { aboveSince = now }
                if now - (aboveSince ?? now) >= 0.35 {
                    phase = .flashing; flashStarted = now; aboveSince = nil
                }
            } else { aboveSince = nil }
        case .flashing, .active:
            if rpm < boundary - 500 {
                if belowSince == nil { belowSince = now }
                if now - (belowSince ?? now) >= 1.5 { clearVisualState(); return }
            } else { belowSince = nil }
            if phase == .flashing, let started = flashStarted, now - started >= Self.flashDuration {
                phase = .active
                flashStarted = nil
            }
        }
    }

    func textOpacity(at now: Double, reducedMotion: Bool) -> Double {
        guard phase == .flashing, let started = flashStarted, now.isFinite else { return 1 }
        if reducedMotion { return 1 }
        let elapsed = min(max(now - started, 0), Self.flashDuration)
        // Three soft 1 Hz pulses; never flash the full screen or cover numerical readings.
        let cycle = elapsed.truncatingRemainder(dividingBy: 1)
        return 0.12 + 0.88 * pow(cos(cycle * .pi), 2)
    }

    mutating func reset() { self = Self() }
    private mutating func clearVisualState() {
        phase = .normal; flashStarted = nil; aboveSince = nil; belowSince = nil
    }
}
