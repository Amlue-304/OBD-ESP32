import Foundation

/// Inputs carry actual sample clocks: drawing another frame never refreshes telemetry.
struct RetroEngineInput: Equatable {
    var rpm: Double?
    var rpmTime: Double?
    var rpmMaximumAge: Double = 1
    var throttle: Double?
    var throttleTime: Double?
    var throttleMaximumAge: Double = 5
    var demoGear: Int?
    var isDemo = false
}

/// Bounded visual motion, not measured vibration, belt speed or calibrated throttle angle.
struct RetroEngineMotion {
    enum Impulse: String { case none, startup, demoShift, rpmTransient }
    private(set) var pulleyAngles = [Double](repeating: 0, count: 4)
    private(set) var beltPhase = 0.0
    private(set) var vibrationPhase = 0.0
    private(set) var rpm = 0.0
    private(set) var throttle: Double?
    private(set) var impulse: Impulse = .none
    private(set) var impulseStrength = 0.0
    private(set) var offsetX = 0.0
    private(set) var offsetY = 0.0
    private(set) var rotation = 0.0
    private(set) var hoseFlex = 0.0
    private var targetRPM = 0.0
    private var targetThrottle: Double?
    private var rpmTime: Double?
    private var throttleTime: Double?
    private var rpmMaximumAge = 1.0
    private var throttleMaximumAge = 5.0
    private var previousRPM: (value: Double, time: Double)?
    private var previousGear: Int?
    private var startupArmed = false
    private var demoMode: Bool?
    private var impulseAge = 0.0
    private var impulseInitial = 0.0
    private var lastImpulseTime = -Double.infinity

    static func visualRevolutionsPerSecond(rpm: Double) -> Double {
        guard rpm.isFinite, rpm > 0 else { return 0 }
        // Compress high RPM to prevent aliasing/reverse-looking spokes at 30 fps.
        return 6 * (1 - exp(-rpm / 2400))
    }

    mutating func receive(_ input: RetroEngineInput, now: Double) {
        guard now.isFinite else { return }
        if let mode = demoMode, mode != input.isDemo { self = Self() }
        demoMode = input.isDemo
        rpmMaximumAge = Self.age(input.rpmMaximumAge, fallback: 1)
        throttleMaximumAge = Self.age(input.throttleMaximumAge, fallback: 5)
        if let value = input.throttle, value.isFinite, (0...100).contains(value),
           let time = input.throttleTime, Self.fresh(time, now: now, age: throttleMaximumAge) {
            if throttleTime == nil || time > throttleTime! {
                targetThrottle = value / 100
                throttleTime = time
                if throttle == nil { throttle = targetThrottle }
            }
        } else { throttle = nil; targetThrottle = nil; throttleTime = nil }

        guard let value = input.rpm, value.isFinite, (0...16383.75).contains(value),
              let time = input.rpmTime, Self.fresh(time, now: now, age: rpmMaximumAge) else {
            clearRPM()
            return
        }
        guard rpmTime == nil || time > rpmTime! else { return }
        let previous = previousRPM
        targetRPM = value
        rpmTime = time
        previousRPM = (value, time)
        if value < 100 { startupArmed = true }
        if let previous {
            let dt = time - previous.time
            if dt > 0 && dt <= 1.5 {
                if startupArmed && value >= 300 {
                    trigger(.startup, strength: 1, now: now)
                    startupArmed = false
                } else if !input.isDemo, previous.value > 500, value > 500,
                          abs(value - previous.value) >= 700,
                          abs(value - previous.value) / dt > 1600, now - lastImpulseTime > 1 {
                    // An RPM transient is a visual torque-change estimate, never a detected gear.
                    trigger(.rpmTransient, strength: 0.4, now: now)
                }
            } else {
                startupArmed = value < 100
                clearImpulse()
            }
        }
        if input.isDemo, value >= 300, let gear = input.demoGear, (0...6).contains(gear) {
            if let previousGear, previousGear > 0, gear > 0, previousGear != gear,
               let previous, time - previous.time <= 1.5 {
                trigger(.demoShift, strength: 0.65, now: now)
            }
            previousGear = gear
        } else { previousGear = nil }
    }

    mutating func advance(dt: Double, now: Double, reducedMotion: Bool = false) {
        guard dt.isFinite, dt >= 0, now.isFinite else { return }
        if !(rpmTime.map({ Self.fresh($0, now: now, age: rpmMaximumAge) }) ?? false) { clearRPM() }
        if !(throttleTime.map({ Self.fresh($0, now: now, age: throttleMaximumAge) }) ?? false) {
            throttle = nil; targetThrottle = nil; throttleTime = nil
        }
        if reducedMotion {
            rpm = targetRPM; throttle = targetThrottle
            clearImpulse(); settleBody()
            return
        }
        if dt > 0.5 { clearImpulse(); settleBody(); return }
        guard dt > 0 else { return }
        let step = min(dt, 0.1)
        let previous = rpm
        rpm = targetRPM + (rpm - targetRPM) * exp(-step / 0.10)
        if rpm < 0.5 && targetRPM == 0 { rpm = 0 }
        if let targetThrottle, let current = throttle {
            throttle = targetThrottle + (current - targetThrottle) * exp(-step / 0.12)
        }
        let rps = Self.visualRevolutionsPerSecond(rpm: (previous + rpm) / 2)
        // Radius ratios share one belt drive; these are artwork proportions, not vehicle calibration.
        for index in pulleyAngles.indices {
            let ratio = [1.0, 1.55, 1.8, 1.65][index]
            pulleyAngles[index] = (pulleyAngles[index] + rps * 2 * .pi * ratio * step)
                .truncatingRemainder(dividingBy: 2 * .pi)
        }
        beltPhase = (beltPhase + rps * 75 * step).truncatingRemainder(dividingBy: 18)
        vibrationPhase = (vibrationPhase + (rpm > 0 ? 3 + 4 * min(rpm / 7000, 1) : 0) * 2 * .pi * step)
            .truncatingRemainder(dividingBy: 2 * .pi)
        impulseAge += step
        impulseStrength = impulseInitial * exp(-impulseAge / 0.23)
        if impulseAge > 1.4 || impulseStrength < 0.002 { clearImpulse() }
        let steady = rpm > 0 ? 0.35 / (1 + rpm / 3500) : 0
        let shock = sin(impulseAge * 2 * .pi * 7) * impulseStrength
        offsetX = steady * sin(vibrationPhase) + shock * 3.2
        offsetY = steady * 0.55 * sin(vibrationPhase * 2) + shock * 1.1
        rotation = steady * 0.13 * sin(vibrationPhase) + shock * 1.3
        hoseFlex = (rpm > 0 ? 3.5 * sin(vibrationPhase + 0.8) : 0) + shock * 3
    }

    private mutating func trigger(_ kind: Impulse, strength: Double, now: Double) {
        impulse = kind; impulseInitial = strength; impulseStrength = strength
        impulseAge = 0; lastImpulseTime = now
    }
    private mutating func clearImpulse() {
        impulse = .none; impulseInitial = 0; impulseStrength = 0; impulseAge = 0
    }
    private mutating func settleBody() { offsetX = 0; offsetY = 0; rotation = 0; hoseFlex = 0 }
    private mutating func clearRPM() {
        targetRPM = 0; rpm = 0; rpmTime = nil; previousRPM = nil; previousGear = nil; startupArmed = false
        clearImpulse(); settleBody()
    }
    private static func fresh(_ time: Double, now: Double, age: Double) -> Bool {
        time.isFinite && now >= time && now - time <= age
    }
    private static func age(_ value: Double, fallback: Double) -> Double {
        value.isFinite && value > 0 ? min(value, 120) : fallback
    }
}

/// A presentation-only interpolation: no prediction, no telemetry rewriting, no sample history.
struct RetroReadoutSample: Equatable {
    var value: Double?
    var time: Double?
    var maximumAge: Double
    var isDemo: Bool
}

struct RetroReadoutTransition {
    private var origin: Double?
    private var target: Double?
    private var began = 0.0
    private var sample: RetroReadoutSample?
    var duration = 0.18

    mutating func receive(_ incoming: RetroReadoutSample, now: Double) {
        guard incoming != sample else { return }
        let previous = value(at: now)
        let sameSession = sample?.isDemo == incoming.isDemo
        sample = incoming
        guard Self.fresh(incoming, now: now) else { origin = nil; target = nil; return }
        origin = sameSession ? previous ?? incoming.value : incoming.value
        target = incoming.value
        began = now
    }

    func value(at now: Double, reducedMotion: Bool = false) -> Double? {
        guard let sample, Self.fresh(sample, now: now), let target, let origin else { return nil }
        if reducedMotion { return target }
        let fraction = min(max((now - began) / max(duration, 0.001), 0), 1)
        return fraction >= 1 || origin == target ? target : origin + (target - origin) * fraction
    }

    private static func fresh(_ sample: RetroReadoutSample, now: Double) -> Bool {
        guard now.isFinite, let value = sample.value, value.isFinite, value >= 0,
              let time = sample.time, time.isFinite, sample.maximumAge.isFinite,
              sample.maximumAge > 0 else { return false }
        return now >= time && now - time <= sample.maximumAge
    }
}
