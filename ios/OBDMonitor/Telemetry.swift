import Foundation

enum VehicleMetric: String, CaseIterable, Identifiable {
    case speed, rpm, coolant, oil, voltage, intakeTemperature
    case manifoldPressure, barometricPressure, fuelLevel, ambientTemperature
    case engineLoad, massAirFlow, throttlePosition, acceleratorPosition
    case ignitionAdvance

    var id: String { rawValue }
    var title: String {
        switch self {
        case .speed: return "车速"
        case .rpm: return "发动机转速"
        case .coolant: return "水温"
        case .oil: return "机油温度"
        case .voltage: return "控制模块电压"
        case .intakeTemperature: return "进气温度"
        case .manifoldPressure: return "歧管绝对压力"
        case .barometricPressure: return "大气压力"
        case .fuelLevel: return "油箱液位"
        case .ambientTemperature: return "车外温度"
        case .engineLoad: return "计算发动机负荷"
        case .massAirFlow: return "进气质量流量"
        case .throttlePosition: return "绝对节气门位置"
        case .acceleratorPosition: return "加速踏板位置 D"
        case .ignitionAdvance: return "点火提前角"
        }
    }
    var unit: String {
        switch self {
        case .speed: return "km/h"
        case .rpm: return "rpm"
        case .coolant, .oil, .intakeTemperature, .ambientTemperature: return "°C"
        case .voltage: return "V"
        case .manifoldPressure, .barometricPressure: return "kPa"
        case .fuelLevel, .engineLoad, .throttlePosition, .acceleratorPosition: return "%"
        case .massAirFlow: return "g/s"
        case .ignitionAdvance: return "°"
        }
    }
    var command: OBDCommand {
        switch self {
        case .speed: return .speed
        case .rpm: return .rpm
        case .coolant: return .coolant
        case .oil: return .oil
        case .voltage: return .voltage
        case .intakeTemperature: return .intakeTemperature
        case .manifoldPressure: return .manifoldPressure
        case .barometricPressure: return .barometricPressure
        case .fuelLevel: return .fuelLevel
        case .ambientTemperature: return .ambientTemperature
        case .engineLoad: return .engineLoad
        case .massAirFlow: return .massAirFlow
        case .throttlePosition: return .throttlePosition
        case .acceleratorPosition: return .acceleratorPosition
        case .ignitionAdvance: return .ignitionAdvance
        }
    }
    var pid: UInt8 { UInt8(command.rawValue.dropFirst(2), radix: 16)! }
    var byteCount: Int { self == .rpm || self == .voltage || self == .massAirFlow ? 2 : 1 }
    func format(_ value: Double) -> String {
        let format: String
        switch self {
        case .voltage, .massAirFlow: format = "%.2f"
        case .engineLoad, .throttlePosition, .acceleratorPosition, .ignitionAdvance: format = "%.1f"
        default: format = "%.0f"
        }
        return String(format: format, value)
    }
    func interval(in focus: PollingFocus) -> TimeInterval {
        switch focus {
        case .retro:
            switch self {
            case .speed, .rpm: return 0.25
            case .throttlePosition: return 1
            case .coolant, .oil: return 4
            case .voltage, .manifoldPressure: return 10
            case .intakeTemperature: return 15
            default: return 30
            }
        case .speedometer:
            switch self {
            case .speed: return 0.15
            case .rpm: return 0.5
            case .coolant, .oil: return 3
            case .voltage, .manifoldPressure: return 10
            case .intakeTemperature: return 15
            case .barometricPressure: return 30
            case .fuelLevel, .ambientTemperature: return 15
            case .engineLoad, .massAirFlow, .throttlePosition, .acceleratorPosition: return 30
            case .ignitionAdvance: return 30
            }
        case .engine:
            switch self {
            case .rpm: return 0.2
            case .coolant, .oil: return 2
            case .speed, .voltage: return 5
            case .manifoldPressure: return 1
            case .intakeTemperature: return 3
            case .barometricPressure: return 10
            case .fuelLevel, .ambientTemperature: return 15
            case .engineLoad, .massAirFlow, .throttlePosition, .acceleratorPosition: return 3
            case .ignitionAdvance: return 2
            }
        case .home, .vehicle:
            switch self {
            case .speed: return focus == .vehicle ? 0.5 : 1
            case .rpm: return 1
            case .coolant, .oil, .voltage: return 2
            case .intakeTemperature, .manifoldPressure, .fuelLevel, .ambientTemperature: return 5
            case .barometricPressure: return 30
            case .engineLoad, .massAirFlow, .throttlePosition, .acceleratorPosition: return 10
            case .ignitionAdvance: return 10
            }
        }
    }
    func staleAfter(in focus: PollingFocus, intervalScale: Double = 1) -> TimeInterval {
        max(self == .speed || self == .rpm ? 1 : 5, interval(in: focus) * intervalScale * 2.5)
    }
}

enum PollingFocus { case home, speedometer, engine, vehicle, retro }

/// Calculated values are separate from PIDs and never enter the OBD queue.
enum CalculatedMetric: String, Identifiable {
    case manifoldGaugePressure
    var id: String { rawValue }
    var title: String { "歧管表压（计算）" }
    var unit: String { "bar" }
    var dependencies: Set<VehicleMetric> { [.manifoldPressure, .barometricPressure] }
    func format(_ value: Double) -> String { String(format: "%+.2f", value == 0 ? 0 : value) }

    func reading(from readings: [VehicleMetric: TelemetryReading], focus: PollingFocus,
                 now: TimeInterval, intervalScale: Double = 1) -> TelemetryReading? {
        guard let map = readings[.manifoldPressure], let baro = readings[.barometricPressure],
              map.isFresh(metric: .manifoldPressure, focus: focus, now: now, intervalScale: intervalScale),
              baro.isFresh(metric: .barometricPressure, focus: focus, now: now, intervalScale: intervalScale),
              map.value.isFinite, baro.value.isFinite,
              map.value >= 0, map.value < 255, baro.value > 0, baro.value <= 255 else { return nil }
        // PID 0B at its current default ceiling cannot establish the real boost.
        return TelemetryReading(value: (map.value - baro.value) / 100,
                                uptime: min(map.uptime, baro.uptime))
    }
}

enum MetricDisplayItem: Identifiable {
    case measured(VehicleMetric)
    case calculated(CalculatedMetric)
    var id: String {
        switch self {
        case .measured(let metric): return "measured-" + metric.rawValue
        case .calculated(let metric): return "calculated-" + metric.rawValue
        }
    }
}

/// Short-lived valid replies must not allow endless reconnect cycles.
struct ReconnectBudget {
    static let maximumAttempts = 5
    static let healthyResetInterval: TimeInterval = 30
    private(set) var attempts = 0
    private var healthySince: TimeInterval?

    mutating func connectionEnded() { healthySince = nil }

    mutating func nextDelay() -> TimeInterval? {
        connectionEnded()
        guard attempts < Self.maximumAttempts else { return nil }
        attempts += 1
        return min(pow(2, Double(attempts - 1)), 10)
    }

    mutating func recordValidReply(at now: TimeInterval) {
        guard now.isFinite else { return }
        guard let start = healthySince, now >= start else {
            healthySince = now
            return
        }
        if now - start >= Self.healthyResetInterval { attempts = 0 }
    }
}

struct TelemetryReading {
    let value: Double
    let uptime: TimeInterval
    func isFresh(metric: VehicleMetric, focus: PollingFocus, now: TimeInterval, intervalScale: Double = 1) -> Bool {
        now >= uptime && now - uptime <= metric.staleAfter(in: focus, intervalScale: intervalScale)
    }
}

struct PollingScheduler {
    private var lastSent: [VehicleMetric: TimeInterval] = [:]
    mutating func record(_ metric: VehicleMetric, at now: TimeInterval) { lastSent[metric] = now }
    func next(at now: TimeInterval, focus: PollingFocus, available: Set<VehicleMetric>, intervalScale: Double = 1) -> (metric: VehicleMetric, delay: TimeInterval)? {
        let first: VehicleMetric = focus == .engine ? .rpm : .speed
        let order = [first] + VehicleMetric.allCases.filter { $0 != first }
        var selected: (metric: VehicleMetric, due: TimeInterval)?
        for metric in order where available.contains(metric) {
            let due = lastSent[metric].map { $0 + metric.interval(in: focus) * intervalScale } ?? now
            if selected == nil || due < selected!.due { selected = (metric, due) }
        }
        return selected.map { ($0.metric, max(0, $0.due - now)) }
    }
}

/// Illustrative six-speed driving cycle, not a calibrated model of the owner's
/// gearbox. A shared frame keeps speed, RPM and the displayed demo gear in sync.
enum DemoTelemetry {
    struct DriveState {
        enum Phase { case starting, idle, accelerating, cruising, decelerating, stopped }
        let speed: Double
        let rpm: Double
        let gear: Int // 0 = neutral, confined to explicit demo mode.
        let phase: Phase
    }
    static let cycleDuration: TimeInterval = 74
    // Representative engine RPM per km/h in each engaged gear.
    private static let rpmPerSpeed = [0.0, 135, 85, 62, 47, 35, 27]
    private static let speedProfile: [(Double, Double)] = [
        (0, 0), (4, 0), (7, 38), (10, 65), (13, 94), (17, 125),
        (23, 160), (32, 200), (38, 200), (48, 110), (53, 80),
        (58, 55), (62, 35), (66, 18), (70, 0), (74, 0)
    ]
    private static let shifts: [(time: Double, from: Int, to: Int)] = [
        (7, 1, 2), (10, 2, 3), (13, 3, 4), (17, 4, 5), (23, 5, 6),
        (48, 6, 5), (53, 5, 4), (58, 4, 3), (62, 3, 2), (66, 2, 1)
    ]

    static func driveState(elapsed: TimeInterval, fixedSpeed: Int?) -> DriveState {
        if let fixedSpeed {
            let speed = Double(min(max(fixedSpeed, 0), 255))
            let gear: Int = speed == 0 ? 0 : speed < 15 ? 1 : speed < 30 ? 2 : speed < 50 ? 3 : speed < 70 ? 4 : speed < 95 ? 5 : 6
            return DriveState(speed: speed, rpm: max(850, speed * rpmPerSpeed[gear]), gear: gear,
                              phase: speed == 0 ? .idle : .cruising)
        }
        let time = (elapsed.isFinite ? max(0, elapsed) : 0).truncatingRemainder(dividingBy: cycleDuration)
        let speed = interpolate(time, points: speedProfile)
        if time < 4 {
            let rpm = interpolate(time, points: [(0, 0), (0.25, 250), (0.75, 1150), (1.75, 850), (4, 850)])
            return DriveState(speed: 0, rpm: rpm, gear: 0, phase: time < 1.75 ? .starting : .idle)
        }
        if time >= 70 {
            return DriveState(speed: 0, rpm: time < 73 ? 850 : 850 * (74 - time), gear: 0, phase: .stopped)
        }
        let phase: DriveState.Phase = time < 32 ? .accelerating : time < 38 ? .cruising : .decelerating
        let latestShift = shifts.last { $0.time <= time }
        let gear = latestShift?.to ?? 1
        var rpm = max(850, speed * rpmPerSpeed[gear])
        if let shift = latestShift, time - shift.time < 0.45 {
            let progress = (time - shift.time) / 0.45
            let blend = progress * progress * (3 - 2 * progress)
            let before = max(850, speed * rpmPerSpeed[shift.from])
            rpm = before + (rpm - before) * blend
        }
        // Brief clutch slip during launch, then engine speed is coupled to road speed.
        if time < 6 { rpm += 600 * sin((time - 4) / 2 * .pi) }
        return DriveState(speed: speed, rpm: min(max(rpm, 0), 6900), gear: gear, phase: phase)
    }

    private static func interpolate(_ time: Double, points: [(Double, Double)]) -> Double {
        for index in 1..<points.count where time <= points[index].0 {
            let (t0, v0) = points[index - 1], (t1, v1) = points[index]
            return v0 + (v1 - v0) * min(max((time - t0) / (t1 - t0), 0), 1)
        }
        return points.last?.1 ?? 0
    }

    static func values(elapsed: TimeInterval, fixedSpeed: Int?) -> [VehicleMetric: Double] {
        values(elapsed: elapsed, drive: driveState(elapsed: elapsed, fixedSpeed: fixedSpeed))
    }

    /// Illustrative DBW start/idle cycle; never applied to real vehicle readings.
    static func throttlePosition(elapsed: TimeInterval, drive: DriveState) -> Double {
        let time = (elapsed.isFinite ? max(0, elapsed) : 0).truncatingRemainder(dividingBy: cycleDuration)
        switch drive.phase {
        case .starting:
            return interpolate(time, points: [(0, 0), (0.18, 10), (0.55, 32), (1.15, 18), (1.75, 12)])
        case .idle: return 12
        case .stopped: return drive.rpm > 0 ? 12 * min(drive.rpm / 850, 1) : 0
        case .decelerating: return 6
        case .cruising: return 24
        case .accelerating:
            // A smooth driver demand, with a short lift during the explicit demo shifts.
            let demand = 58 + 15 * sin((time - 4) / 28 * .pi)
            let lift = shifts.filter { $0.to > $0.from }.map { exp(-pow((time - $0.time) / 0.20, 2)) }.max() ?? 0
            return max(12, demand - 43 * lift)
        }
    }

    static func values(elapsed: TimeInterval, drive: DriveState) -> [VehicleMetric: Double] {
        let time = elapsed.isFinite ? max(0, elapsed) : 0
        let speed = drive.speed
        let accelerating = drive.phase == .accelerating
        let braking = drive.phase == .decelerating
        return [
            .speed: speed,
            .rpm: drive.rpm,
            .coolant: 88 + sin(time / 30) * 3,
            .oil: 94 + sin(time / 40) * 4,
            .voltage: 13.9 + sin(time / 8) * 0.15,
            .intakeTemperature: 35 + sin(time / 15) * 4,
            .manifoldPressure: braking ? 30 : accelerating ? 105 + speed * 0.35 : 95,
            .barometricPressure: 102,
            .fuelLevel: 58,
            .ambientTemperature: 18,
            .engineLoad: braking ? 8 : accelerating ? 48 + speed * 0.15 : speed == 0 ? 20 : 32,
            .massAirFlow: braking ? 2 + speed * 0.05 : 4 + speed * (accelerating ? 0.45 : 0.18),
            .throttlePosition: throttlePosition(elapsed: time, drive: drive),
            .acceleratorPosition: braking ? 0 : accelerating ? 72 : speed == 0 ? 0 : 24,
            .ignitionAdvance: 8 + sin(time / 4) * 12
        ]
    }
}

/// Only successfully read, current values belong on a live instrument panel.
enum TelemetryVisibility {
    static func visible(readings: [VehicleMetric: TelemetryReading], supported: Set<VehicleMetric>,
                        unavailable: Set<VehicleMetric>, focus: PollingFocus, now: TimeInterval, intervalScale: Double = 1) -> Set<VehicleMetric> {
        Set(supported.subtracting(unavailable).filter { metric in
            guard let reading = readings[metric], reading.value.isFinite else { return false }
            return reading.isFresh(metric: metric, focus: focus, now: now, intervalScale: intervalScale)
        })
    }
}
