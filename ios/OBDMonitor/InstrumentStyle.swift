import Foundation

/// Each style consumes the same telemetry; styling never owns a BLE connection.
enum InstrumentStyle: String, CaseIterable, Identifiable {
    case classic
    case cockpitNight
    case sportPerformance
    case sportTrack
    case retro

    static let preferenceKey = "dashboard.style"
    var id: String { rawValue }
    var title: String {
        switch self {
        case .classic: return "经典仪表"
        case .cockpitNight: return "座舱夜间"
        case .sportPerformance: return "运动性能"
        case .sportTrack: return "运动赛道"
        case .retro: return "复古红线"
        }
    }
    var subtitle: String {
        switch self {
        case .classic: return "黄色光环 · 数字车速"
        case .cockpitNight: return "绿色刻度 · 橙色指针"
        case .sportPerformance: return "弧形转速 · 彩虹桥落日"
        case .sportTrack: return "档位优先 · 纯净转速条"
        case .retro: return "2D 发动机 · 白色敞篷"
        }
    }
    var symbol: String {
        switch self {
        case .classic: return "speedometer"
        case .cockpitNight: return "moon.stars"
        case .sportPerformance: return "flag.checkered"
        case .sportTrack: return "gauge.with.dots.needle.67percent"
        case .retro: return "flame"
        }
    }
    var prefersLandscape: Bool { self != .classic }

    static var saved: InstrumentStyle {
        InstrumentStyle(rawValue: UserDefaults.standard.string(forKey: preferenceKey) ?? "") ?? .cockpitNight
    }
}

/// A visual range for the Retro theme, independent of the connected vehicle's rev limit.
enum RetroRPMScale {
    static let maximum = 9000.0
    static func fraction(rpm: Double?) -> Double? {
        guard let rpm, rpm.isFinite, rpm >= 0 else { return nil }
        return min(rpm / maximum, 1)
    }
    static func angle(rpm: Double) -> Double {
        180 + (fraction(rpm: rpm) ?? 0) * 180
    }
}

/// Display range only. The colored zones are a visual reference, not a
/// vehicle-specific rev limit or a command to change gear.
enum SportRPMScale {
    static let maximum = 7000.0
    static let segmentCount = 36

    static func fraction(rpm: Double?) -> Double? {
        guard let rpm, rpm.isFinite, rpm >= 0 else { return nil }
        return min(rpm / maximum, 1)
    }

    static func litSegments(rpm: Double?) -> Int {
        guard let fraction = fraction(rpm: rpm) else { return 0 }
        return Int(ceil(fraction * Double(segmentCount)))
    }
}

enum NightPanelScale {
    static let lowMaximum = 60
    static let middleMaximum = 100
    static let maximum = 260

    enum Segment: Int, CaseIterable { case low, middle, high }

    static func stage(speed: Int?) -> Segment {
        guard let speed, speed >= lowMaximum else { return .low }
        return speed >= middleMaximum ? .high : .middle
    }

    static func segment(forMark mark: Int) -> Segment {
        if mark <= lowMaximum { return .low }
        return mark <= middleMaximum ? .middle : .high
    }

    static func isVisible(_ segment: Segment, speed: Int?) -> Bool {
        segment.rawValue <= stage(speed: speed).rawValue
    }

    static func visibleMaximum(speed: Int?) -> Int {
        switch stage(speed: speed) {
        case .low: return lowMaximum
        case .middle: return middleMaximum
        case .high: return maximum
        }
    }

    static func angle(speed: Double) -> Double {
        // The scale stays fixed when the high range turns on or off.
        145 + min(max(speed, 0), Double(maximum)) / Double(maximum) * 250
    }
}

/// Stable identifiers keep background and foreground independently replaceable.
enum SportBackground: String, CaseIterable, Identifiable {
    case studio, rainbowBridge, nightTunnel, coastalSunset, portrait, custom
    var id: String { rawValue }
    var title: String {
        switch self {
        case .studio: return "暗调影棚"
        case .rainbowBridge: return "彩虹桥落日"
        case .nightTunnel: return "冷色夜间隧道"
        case .coastalSunset: return "海岸落日"
        case .portrait: return "原图写真"
        case .custom: return "我的背景"
        }
    }
    var assetName: String {
        switch self {
        case .studio: return "SportStudio"
        case .rainbowBridge: return "RainbowBridge"
        case .nightTunnel: return "NightTunnel"
        case .coastalSunset: return "CoastalSunset"
        case .portrait: return "SportPortrait"
        case .custom: return "SportStudio"
        }
    }
    var containsCar: Bool { self == .portrait }
    static func restored(_ raw: String?, customAvailable: Bool) -> Self {
        guard let value = raw.flatMap(Self.init(rawValue:)), value != .custom || customAvailable else { return .studio }
        return value
    }
}

enum SportCar: String, CaseIterable, Identifiable {
    case photo, model3D, custom
    var id: String { rawValue }
    var title: String {
        switch self {
        case .photo: return "运动 · 青铜 TC-4"
        case .model3D: return "运动 3D · 原装轮毂"
        case .custom: return "我的车模"
        }
    }
    static func selectedAfterOwnerModelUpgrade(_ raw: String?, customAvailable: Bool, alreadyMigrated: Bool) -> Self {
        let selection = restored(raw, customAvailable: customAvailable)
        return !alreadyMigrated && selection != .custom ? .model3D : selection
    }
    var assetName: String { "SportPhotoCar" }
    static func restored(_ raw: String?, customAvailable: Bool) -> Self {
        guard let value = raw.flatMap(Self.init(rawValue:)), value != .custom || customAvailable else { return .photo }
        return value
    }
}

/// Axis-separated camera controls. Angles are stored in radians.
enum SportOrbit {
    static let defaultYaw = -0.65
    static let defaultPitch = 0.20
    static let pitchRange = 0.0...(Double.pi / 6)

    static func boundedPitch(_ value: Double) -> Double {
        value.isFinite ? min(max(value, pitchRange.lowerBound), pitchRange.upperBound) : defaultPitch
    }

    static func normalizedYaw(_ value: Double) -> Double {
        guard value.isFinite else { return defaultYaw }
        let fullTurn = 2 * Double.pi
        var wrapped = (value + .pi).truncatingRemainder(dividingBy: fullTurn)
        if wrapped < 0 { wrapped += fullTurn }
        return wrapped - .pi
    }

    static func horizontalDrag(start: Double, translation: Double, width: Double) -> Double {
        guard translation.isFinite, width.isFinite else { return normalizedYaw(start) }
        let sensitivity = 2 * Double.pi / (max(width, 80) * 1.75)
        return normalizedYaw(normalizedYaw(start) - translation * sensitivity)
    }

    static func verticalDrag(start: Double, translation: Double, height: Double) -> Double {
        guard translation.isFinite, height.isFinite else { return boundedPitch(start) }
        let sensitivity = pitchRange.upperBound / max(height * 0.5, 80)
        return boundedPitch(boundedPitch(start) - translation * sensitivity)
    }
}

/// Horizontal showcase motion, separate from wheel/telemetry animation.
struct SportTurntable {
    static let baseSpeed = 2 * Double.pi / 30
    static let maxSpeed = Double.pi / 2
    private(set) var angle = 0.0
    private(set) var speed = baseSpeed

    mutating func swipe(velocity: Double, width: Double) {
        guard velocity.isFinite, width.isFinite, width > 0, abs(velocity) > 20 else { return }
        let magnitude = min(max(abs(velocity) / max(width, 80) * .pi, Self.baseSpeed), Self.maxSpeed)
        speed = velocity > 0 ? magnitude : -magnitude
    }

    mutating func advance(dt: Double, dragging: Bool) {
        guard dt.isFinite, dt > 0 else { return }
        let step = min(dt, 0.1) // Do not jump after backgrounding the app.
        let target = speed < 0 ? -Self.baseSpeed : Self.baseSpeed
        // Integrate the exponential exactly for consistent motion at 15/30/60 Hz.
        let decay = exp(-step / 1.2)
        let travel = dragging ? speed * step : target * step + (speed - target) * 1.2 * (1 - decay)
        angle = SportOrbit.normalizedYaw(angle + travel)
        if !dragging { speed = target + (speed - target) * decay }
    }

    mutating func restoreSpeed() { speed = Self.baseSpeed }
}

/// Bounded 2D presentation of a static image; independent of vehicle telemetry.
struct SportCarPresentation: Codable, Equatable {
    static let scaleRange = 0.6...1.5
    static let rotationRange = -180.0...180.0
    static let lightRange = 0.2...1.0
    static let positionRange = 0.05...0.95
    var scale: Double
    var rotation: Double
    var light: Double
    var positionX: Double
    var positionY: Double

    init(scale: Double = 1, rotation: Double = 0, light: Double = 0.70,
         positionX: Double = 0.72, positionY: Double = 0.70) {
        self.scale = Self.bounded(scale, range: Self.scaleRange, fallback: 1)
        self.rotation = Self.bounded(rotation, range: Self.rotationRange, fallback: 0)
        self.light = Self.bounded(light, range: Self.lightRange, fallback: 0.70)
        self.positionX = Self.bounded(positionX, range: Self.positionRange, fallback: 0.72)
        self.positionY = Self.bounded(positionY, range: Self.positionRange, fallback: 0.70)
    }

    private enum CodingKeys: String, CodingKey { case scale, rotation, light, positionX, positionY }

    init(from decoder: Decoder) throws {
        let values = try decoder.container(keyedBy: CodingKeys.self)
        self.init(scale: try values.decodeIfPresent(Double.self, forKey: .scale) ?? 1,
                  rotation: try values.decodeIfPresent(Double.self, forKey: .rotation) ?? 0,
                  light: try values.decodeIfPresent(Double.self, forKey: .light) ?? 0.70,
                  positionX: try values.decodeIfPresent(Double.self, forKey: .positionX) ?? 0.72,
                  positionY: try values.decodeIfPresent(Double.self, forKey: .positionY) ?? 0.70)
    }

    static func restored(_ data: Data?) -> Self {
        guard let data, let stored = try? JSONDecoder().decode(Self.self, from: data) else { return Self() }
        return Self(scale: stored.scale, rotation: stored.rotation, light: stored.light,
                    positionX: stored.positionX, positionY: stored.positionY)
    }

    private static func bounded(_ value: Double, range: ClosedRange<Double>, fallback: Double) -> Double {
        value.isFinite ? min(max(value, range.lowerBound), range.upperBound) : fallback
    }
}
