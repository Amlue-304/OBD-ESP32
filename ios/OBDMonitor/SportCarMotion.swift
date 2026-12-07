import Foundation

/// Visual estimates only. Does not identify brake pedal state or add OBD requests.
struct SportCarMotion {
    static let wheelRadius = 0.325 // metres; visual reference, not tyre calibration
    private(set) var wheelAngle = 0.0
    private(set) var braking = false
    private var speed = 0.0
    private var receivedAt: Double?
    private var lastSample: (speed: Double, time: Double)?
    private var brakeUntil = 0.0

    mutating func receive(speed value: Double?, time: Double) {
        guard time.isFinite, let value, value.isFinite, (0...300).contains(value) else {
            speed = 0; receivedAt = nil; lastSample = nil; braking = false; brakeUntil = 0
            return
        }
        // UI redraws are not new vehicle samples. Preserve the actual sample clock.
        if lastSample?.time == time { return }
        speed = value / 3.6
        receivedAt = time
        if let previous = lastSample {
            let dt = time - previous.time
            if dt > 0.05 && dt < 1.5 {
                let acceleration = (speed - previous.speed) / dt
                if acceleration < -0.7 && previous.speed > 0.5 { brakeUntil = time + 0.5 }
            } else if dt >= 1.5 || dt < 0 { brakeUntil = 0 }
        }
        lastSample = (speed, time)
        braking = time < brakeUntil
    }

    mutating func advance(dt: Double, time: Double) {
        guard dt.isFinite, time.isFinite, dt > 0, let receivedAt,
              time >= receivedAt, time - receivedAt < 1 else { braking = false; return }
        // Bound frame gaps so returning from background never spins through a backlog.
        wheelAngle = (wheelAngle + speed / Self.wheelRadius * min(dt, 0.1))
            .truncatingRemainder(dividingBy: 2 * .pi)
        braking = time < brakeUntil
    }
}
