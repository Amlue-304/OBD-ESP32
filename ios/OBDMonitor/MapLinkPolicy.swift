import Foundation

struct RoundDeviceSelection {
    private let remembered: UUID?
    private let automatic: Bool

    init(remembered: UUID? = nil, automatic: Bool = false) {
        self.remembered = remembered
        self.automatic = automatic
    }

    var preferredIdentifier: UUID? { automatic ? remembered : nil }

    func preferred(in devices: [UUID]) -> UUID? {
        guard let remembered = preferredIdentifier, devices.contains(remembered) else { return nil }
        return remembered
    }

    func onlyNewDevice(in devices: [UUID]) -> UUID? {
        guard automatic, remembered == nil, devices.count == 1 else { return nil }
        return devices.first
    }
}

/// Small, versioned packets fit the default ATT payload. No shared wall clock
/// with the receiver is assumed: age belongs to the original GPS sample.
struct MapLocationSample {
    let latitude: Double
    let longitude: Double
    let course: Double
    let speed: Double
    let accuracy: Double
    let timestamp: Date

    func valid(at now: Date) -> Bool {
        usable(at: now, maxAge: 3, maxAccuracy: 50)
    }
    /// Initial planning can use a recent, accurate origin while waiting for the
    /// next live fix. Driving guidance still uses the stricter live threshold.
    func usableForRoutePlanning(at now: Date) -> Bool {
        usable(at: now, maxAge: 10, maxAccuracy: 35)
    }
    /// A basemap is not a live position.
    func usableForBasemap(at now: Date) -> Bool {
        usable(at: now, maxAge: 120, maxAccuracy: 50)
    }
    private func usable(at now: Date, maxAge: TimeInterval, maxAccuracy: Double) -> Bool {
        let age = now.timeIntervalSince(timestamp)
        return latitude.isFinite && longitude.isFinite && abs(latitude) <= 85 && abs(longitude) <= 180
            && accuracy.isFinite && accuracy >= 0 && accuracy <= maxAccuracy && age >= -0.25 && age < maxAge
    }
    func packet(version: Int, sequence: UInt16, at now: Date) -> Data? {
        guard valid(at: now) else { return nil }
        var data = Data([UInt8(version), 0])
        func append<T: FixedWidthInteger>(_ value: T) {
            var le = value.littleEndian; withUnsafeBytes(of: &le) { data.append(contentsOf: $0) }
        }
        append(Int32((latitude * 1e7).rounded())); append(Int32((longitude * 1e7).rounded()))
        let headingOK = course.isFinite && course >= 0 && course < 360
        if version == 1 {
            append(headingOK ? UInt16(course.rounded()) % 360 : UInt16.max)
        } else if version == 2 {
            let speedOK = speed.isFinite && speed >= 0 && speed <= 100
            data[1] = 1 | (headingOK ? 2 : 0) | (speedOK ? 4 : 0)
            append(headingOK ? UInt16((course * 100).rounded()) % 36000 : UInt16.max)
            append(speedOK ? UInt16((speed * 100).rounded()) : UInt16.max)
            append(UInt16((accuracy * 100).rounded()))
            append(UInt16(max(0, now.timeIntervalSince(timestamp) * 1000).rounded(.down)))
            append(sequence)
        } else { return nil }
        return data
    }
    static func invalidPacket(sequence: UInt16) -> Data {
        var data = Data(repeating: 0, count: 20); data[0] = 2
        for i in 10..<18 { data[i] = 255 }
        data[18] = UInt8(truncatingIfNeeded: sequence); data[19] = UInt8(sequence >> 8)
        return data
    }
}

/// Counts input quality without retaining coordinates or modifying source age.
struct MapLocationHealth {
    private(set) var callbacks = 0, accepted = 0, expired = 0, inaccurate = 0, invalid = 0, outOfOrder = 0
    private(set) var lastCallback: Date?
    private(set) var callbackGapMs: Int?
    private(set) var inputAccuracy: Double?
    private(set) var inputAgeMs: Int?
    mutating func observe(_ samples: [MapLocationSample], newerThan previous: Date?, at now: Date) {
        callbacks += 1
        if let lastCallback { callbackGapMs = max(0, Int(now.timeIntervalSince(lastCallback) * 1000)) }
        lastCallback = now
        if let input = samples.max(by: { $0.timestamp < $1.timestamp }) {
            inputAccuracy = input.accuracy.isFinite ? input.accuracy : nil
            let age = now.timeIntervalSince(input.timestamp)
            inputAgeMs = age.isFinite && abs(age) < 1e9 ? Int(age*1000) : nil
        }
        var hasNew = false
        for fix in samples {
            let age = now.timeIntervalSince(fix.timestamp)
            if age >= 3 || age < -0.25 { expired += 1 }
            else if !fix.accuracy.isFinite || fix.accuracy < 0 || fix.accuracy > 50 { inaccurate += 1 }
            else if !fix.valid(at: now) { invalid += 1 }
            else if let previous, fix.timestamp <= previous { outOfOrder += 1 }
            else { hasNew = true }
        }
        if hasNew { accepted += 1 }
    }
    var counters: [String: Int] {
        ["callbacks": callbacks, "accepted_callbacks": accepted, "expired_samples": expired,
         "inaccurate_samples": inaccurate, "invalid_samples": invalid, "out_of_order_samples": outOfOrder]
    }
}

struct MapWriteWindow {
    private(set) var ticket: UInt64 = 0
    private(set) var started: TimeInterval?
    mutating func begin(at now: TimeInterval) -> UInt64 {
        ticket &+= 1; started = now; return ticket
    }
    mutating func clear() { started = nil; ticket &+= 1 }
    func expired(at now: TimeInterval, ticket expected: UInt64? = nil) -> Bool {
        guard let started, now >= started else { return false }
        return (expected == nil || ticket == expected) && now - started >= 6
    }
}

struct MapReconnectBudget {
    private(set) var attempts = 0
    mutating func reset() { attempts = 0 }
    mutating func take() -> Bool {
        guard attempts < 2 else { return false }
        attempts += 1; return true
    }
    mutating func recoveryDelay() -> TimeInterval { take() ? 0.7 : 30 }
}

/// An explicit navigation tap may wait briefly for GPS and the request cooldown.
/// Consume it before starting network work; cancel/expiry cannot launch later.
struct MapNavigationStart {
    enum Action { case none, wait, plan, expired }
    private var deadline: TimeInterval?

    mutating func request(at now: TimeInterval) { deadline = now + 20 }
    mutating func cancel() { deadline = nil }
    mutating func advance(at now: TimeInterval, connected: Bool, sharing: Bool,
                          usableLocation: Bool, requestAllowed: Bool) -> Action {
        guard let deadline else { return .none }
        guard now < deadline else { cancel(); return .expired }
        guard connected, sharing, usableLocation, requestAllowed else { return .wait }
        cancel()
        return .plan
    }
}

enum MapVisualStyle: UInt8, CaseIterable, Identifiable {
    case coastNeon = 0, nightCity = 2, cyberNeon = 3, retroPaper = 4, greenRadar = 1
    var id: UInt8 { rawValue }
    var title: String {
        switch self {
        case .coastNeon: return "海岸霓虹"
        case .nightCity: return "夜色都市"
        case .cyberNeon: return "赛博霓虹"
        case .retroPaper: return "复古纸地图"
        case .greenRadar: return "绿色雷达"
        }
    }
    var detail: String {
        switch self {
        case .coastNeon: return "暖色街区与粉紫路线"
        case .nightCity: return "深灰底图与紫色路线"
        case .cyberNeon: return "黑底青色道路与品红路线"
        case .retroPaper: return "米黄纸色与深红路线"
        case .greenRadar: return "本地扫频、前方指引与目标"
        }
    }
}

/// ATT acknowledgement only confirms receipt. MR status confirms UI application.
/// Latest selection wins; old firmware is never sent an unsupported command.
struct MapStyleControl {
    private(set) var desired: MapVisualStyle?
    private(set) var confirmed: MapVisualStyle?
    private var capabilities: UInt32?
    var supported: Bool? {
        guard let capabilities else { return nil }
        return capabilities & 32 != 0 && ((desired?.rawValue ?? 0) < 2 || capabilities & 64 != 0)
    }
    private(set) var failed = false
    private var sentAt: TimeInterval?
    private var attempts = 0
    private var needsSend = false
    init(preferred: MapVisualStyle?) { desired = preferred }
    var pending: Bool { supported == true && (needsSend || desired != confirmed) && !failed }
    mutating func select(_ style: MapVisualStyle) {
        desired = style; attempts = 0; sentAt = nil; failed = false; needsSend = true
    }
    mutating func resetConnection() {
        confirmed = nil; capabilities = nil; sentAt = nil; attempts = 0; failed = false; needsSend = false
    }
    mutating func observe(theme: UInt8, capabilities: UInt32) {
        guard let value = MapVisualStyle(rawValue: theme) else { return }
        self.capabilities = capabilities; confirmed = value
        if desired == nil { desired = value }
        if desired == confirmed && !needsSend { attempts = 0; sentAt = nil; failed = false }
    }
    mutating func next(at now: TimeInterval) -> Data? {
        guard pending, let desired else { return nil }
        if let sentAt, now-sentAt < 1 { return nil }
        guard attempts < 3 else { failed = true; return nil }
        attempts += 1; sentAt = now; needsSend = false
        return Data([82, 8, desired.rawValue])
    }
    mutating func rejected() { failed = true }
}

enum MapDemoMode: UInt8 {
    case stopped = 0, playing = 1, paused = 2
}

/// A write acknowledges the command; the readback confirms the display state.
struct MapDemoControl {
    private(set) var supported: Bool?
    private(set) var confirmed: MapDemoMode = .stopped
    private(set) var desired: MapDemoMode?
    private(set) var failed = false
    private var sentAt: TimeInterval?
    private var attempts = 0
    private var needsSend = false

    var pending: Bool { supported == true && desired != nil && (needsSend || desired != confirmed) && !failed }

    mutating func select(_ mode: MapDemoMode) {
        desired = mode; sentAt = nil; attempts = 0; failed = false; needsSend = true
    }
    mutating func resetConnection() {
        supported = nil; confirmed = .stopped; desired = nil
        sentAt = nil; attempts = 0; failed = false; needsSend = false
    }
    mutating func observe(capabilities: UInt32) {
        supported = capabilities & 1024 != 0
        confirmed = capabilities & 2048 == 0 ? .stopped : capabilities & 4096 == 0 ? .playing : .paused
        if desired == confirmed && !needsSend { desired = nil; sentAt = nil; attempts = 0; failed = false }
    }
    mutating func next(at now: TimeInterval) -> Data? {
        guard pending, let desired else { return nil }
        if let sentAt, now - sentAt < 1 { return nil }
        guard attempts < 3 else { failed = true; return nil }
        attempts += 1; sentAt = now; needsSend = false
        return Data([82, 12, desired.rawValue])
    }
    mutating func rejected() { failed = true }
}
