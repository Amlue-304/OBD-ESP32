import Foundation

struct RetroCarInput: Equatable {
    var speed: Double?
    var time: Double?
    var maximumAge: Double = 1
    var demoGear: Int?
    var isDemo = false
}

/// Decorative 2D suspension / airflow, not measured road, suspension or wind data.
struct RetroCarMotion {
    private(set) var wheelAngle = 0.0
    private(set) var windPhase = 0.0
    private(set) var windOpacity = 0.0
    private(set) var heave = 0.0 // artwork pixels; wheels remain on the ground
    private(set) var pitch = 0.0 // degrees, positive = nose up for this left-facing car
    private(set) var shiftStrength = 0.0
    private(set) var speed = 0.0
    private var targetSpeed = 0.0
    private var acceleration = 0.0
    private var accelerationTime = 0.0
    private var sample: (value: Double, time: Double)?
    private var maximumAge = 1.0
    private var mode: Bool?
    private var gear: Int?
    private var roadPhase = 0.0
    private var shiftAge = 0.0
    private var heaveVelocity = 0.0
    private var pitchVelocity = 0.0

    static func visualWheelRate(speed: Double) -> Double {
        guard speed.isFinite, speed > 0 else { return 0 }
        // Representative tyre radius, not a vehicle/tyre calibration.
        return min(speed, 300) / 3.6 / (2 * .pi * 0.31)
    }

    static func wheelBlur(speed: Double) -> Double {
        guard speed.isFinite, speed > 12 else { return 0 }
        // Blend away the five-spoke pattern before its apparent motion aliases.
        let t = min(max((speed - 12) / 33, 0), 1)
        return t * t * (3 - 2 * t)
    }

    mutating func receive(_ input: RetroCarInput, now: Double) {
        guard now.isFinite else { return }
        if let mode, mode != input.isDemo { self = Self() }
        mode = input.isDemo
        maximumAge = input.maximumAge.isFinite && input.maximumAge > 0 ? min(input.maximumAge, 120) : 1
        guard let value = input.speed, value.isFinite, (0...300).contains(value),
              let time = input.time, time.isFinite, now >= time, now - time <= maximumAge else {
            stop(); return
        }
        if let sample, time <= sample.time { return }
        if let previous = sample {
            let dt = time - previous.time
            if dt > 0.04 && dt <= 1.5 {
                acceleration = min(max((value - previous.value) / 3.6 / dt, -5), 5)
                accelerationTime = time
                if input.isDemo, value > 2, let newGear = input.demoGear, (1...6).contains(newGear),
                   let gear, (1...6).contains(gear), newGear != gear {
                    shiftStrength = 1; shiftAge = 0
                    // A short torque-unload pulse, then the damped suspension settles.
                    heaveVelocity += 36
                    pitchVelocity -= 2.2
                }
            } else { acceleration = 0; settle() }
        }
        sample = (value, time)
        targetSpeed = value
        gear = input.isDemo ? input.demoGear : nil
        if value == 0 { speed = 0; acceleration = 0; settle(); windOpacity = 0 }
    }

    mutating func advance(dt: Double, now: Double, reducedMotion: Bool = false) {
        guard now.isFinite, dt.isFinite, dt >= 0 else { return }
        guard let sample, now >= sample.time, now - sample.time <= maximumAge else { stop(); return }
        if reducedMotion { speed = targetSpeed; settle(); windOpacity = 0; return }
        if dt > 0.5 { settle(); return }
        guard dt > 0 else { return }
        if now - accelerationTime > 0.6 { acceleration = 0 }
        // Fixed small spring steps keep variable display cadence stable.
        let count = max(1, Int(ceil(min(dt, 0.1) * 120)))
        let h = min(dt, 0.1) / Double(count)
        for _ in 0..<count {
            speed = targetSpeed + (speed - targetSpeed) * exp(-h / 0.13)
            if targetSpeed == 0 { speed = 0 }
            wheelAngle = (wheelAngle + Self.visualWheelRate(speed: speed) * 2 * .pi * h)
                .truncatingRemainder(dividingBy: 2 * .pi)
            windPhase = (windPhase + (speed > 3 ? 150 + speed * 3 : 0) * h)
                .truncatingRemainder(dividingBy: 900)
            windOpacity = speed > 3 ? min(0.13, (speed - 3) / 1000) : 0
            roadPhase = (roadPhase + (speed > 0 ? 1.3 + min(speed / 140, 1) : 0) * 2 * .pi * h)
                .truncatingRemainder(dividingBy: 2 * .pi)
            // A restrained road-motion illustration, never a claim of measured bumps.
            let road = speed > 1 ? sin(roadPhase) * 2.5 + sin(roadPhase * 2) * 0.8 : 0
            let heaveTarget = road
            let pitchTarget = acceleration * 0.085
            heaveVelocity += ((heaveTarget - heave) * 100 - heaveVelocity * 13) * h
            pitchVelocity += ((pitchTarget - pitch) * 80 - pitchVelocity * 12) * h
            heave = min(max(heave + heaveVelocity * h, -10), 10)
            pitch = min(max(pitch + pitchVelocity * h, -0.75), 0.75)
            shiftAge = min(shiftAge + h, 1.6)
            shiftStrength = shiftStrength > 0 ? exp(-shiftAge / 0.24) : 0
            if shiftAge > 1.5 { shiftStrength = 0 }
        }
    }

    private mutating func settle() {
        heave = 0; pitch = 0; heaveVelocity = 0; pitchVelocity = 0; shiftStrength = 0; shiftAge = 0
    }
    private mutating func stop() {
        sample = nil; targetSpeed = 0; speed = 0; acceleration = 0; gear = nil; windOpacity = 0
        settle()
    }
}
