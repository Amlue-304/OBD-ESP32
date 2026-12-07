import Foundation

var checks = 0
func check(_ condition: @autoclosure () -> Bool, _ label: String) {
    precondition(condition(), label)
    checks += 1
}

let stationary = "010D\r7E8 03 41 0D 00\r7E9 03 41 0D 00\r\r>"
check(OBDProtocol.speed(in: stationary) == 0, "Real stationary speed must remain valid zero")
check(OBDProtocol.speed(in: "7E8 03 41 0D 64\r>") == 100, "Speed byte is km/h")
check(OBDProtocol.speed(in: "7E9 03 41 0D 50\r7E8 03 41 0D 51\r>") == 81, "Keep ECU sources separate")
check(OBDProtocol.speed(in: "7E9 03 41 0D 50\r>") == nil, "Do not silently switch source")
check(OBDProtocol.speed(in: "NO DATA\r>") == nil, "Missing response is not zero")
check(OBDProtocol.speed(in: "7E8 02 41 0D 10\r>") == nil, "Reject wrong payload length")
check(OBDProtocol.speed(in: "7E8 03 41 05 10\r>") == nil, "Reject wrong PID")
check(OBDProtocol.speed(in: "7E8 03 41 0D 100\r>") == nil, "Reject out of byte range")
check(OBDProtocol.supportsSpeed("7E8 06 41 00 BE 3F A8 13\r7E9 06 41 00 98 18 80 01\r>"), "Real car support bitmap")
check(!OBDProtocol.supportsSpeed("7E8 06 41 00 00 00 00 00\r>"), "Unsupported PID must not pass")

// Exercise every possible BLE fragmentation boundary in a recorded reply.
let data = Data(stationary.utf8)
for split in 0...data.count {
    var buffer = OBDResponseBuffer()
    let first = try buffer.append(Data(data.prefix(split)))
    let second = try buffer.append(Data(data.dropFirst(split)))
    check(OBDProtocol.speed(in: first ?? second ?? "") == 0, "Notification split \(split)")
}
var bad = OBDResponseBuffer()
do {
    _ = try bad.append(Data("OK\r>garbage".utf8))
    preconditionFailure("Trailing response data accepted")
} catch OBDProtocolError.unexpectedTrailingData { checks += 1 }
var oversized = OBDResponseBuffer()
do {
    _ = try oversized.append(Data(repeating: 65, count: 65_537))
    preconditionFailure("Oversized response accepted")
} catch OBDProtocolError.oversizedResponse { checks += 1 }
var rate = ResponseRate()
check(rate.record(at: 0) == 0, "No invented initial rate")
check(rate.record(at: 0.5) == 0, "Wait for rate window")
check(rate.record(at: 1) == 2, "Response rate uses intervals")
check(rate.record(at: 12) == 0, "Old samples age out")
check(OBDCommand.allCases.allSatisfy { $0.bytes.count <= 20 }, "Commands fit BLE default payload")
check(NightPanelScale.stage(speed: nil) == .low, "Unknown speed reveals only the low segment")
check(NightPanelScale.visibleMaximum(speed: 59) == 60, "Below 60 reveals only 0 to 60")
check(NightPanelScale.visibleMaximum(speed: 60) == 100, "At 60 reveal up to 100")
check(NightPanelScale.visibleMaximum(speed: 100) == 260, "At 100 reveal the full scale")
check(NightPanelScale.angle(speed: -10) == NightPanelScale.angle(speed: 0), "Clamp negative needle input")
check(NightPanelScale.angle(speed: 300) == NightPanelScale.angle(speed: 260), "Clamp needle to full scale")
check(NightPanelScale.angle(speed: 100) < NightPanelScale.angle(speed: 130), "Needle keeps a fixed increasing mapping")
check(InstrumentStyle.allCases.count == 5 && !InstrumentStyle.classic.prefersLandscape && InstrumentStyle.cockpitNight.prefersLandscape && InstrumentStyle.sportPerformance.prefersLandscape && InstrumentStyle.sportTrack.prefersLandscape && InstrumentStyle.retro.prefersLandscape, "Keep all four existing styles and add the landscape Retro theme")
check(RetroRPMScale.fraction(rpm: nil) == nil && RetroRPMScale.fraction(rpm: .nan) == nil, "Unknown or invalid Retro RPM never lights the gauge")
check(RetroRPMScale.fraction(rpm: -1) == nil && RetroRPMScale.fraction(rpm: .infinity) == nil, "Reject negative or infinite Retro RPM")
check(RetroRPMScale.fraction(rpm: 0) == 0 && RetroRPMScale.angle(rpm: 0) == 180, "Real stopped RPM remains a valid zero")
check(RetroRPMScale.fraction(rpm: 4500) == 0.5 && RetroRPMScale.angle(rpm: 4500) == 270, "Retro tachometer has a fixed midpoint")
check(RetroRPMScale.fraction(rpm: 10000) == 1 && RetroRPMScale.angle(rpm: 10000) == 360, "Retro display clamps over-range RPM without changing readings")
check(SportRPMScale.fraction(rpm: nil) == nil, "Sport missing RPM stays unavailable")
check(SportRPMScale.fraction(rpm: .nan) == nil && SportRPMScale.fraction(rpm: .infinity) == nil, "Sport rejects nonfinite display values")
check(SportRPMScale.fraction(rpm: -1) == nil, "Sport rejects negative RPM")
check(SportRPMScale.fraction(rpm: 0) == 0 && SportRPMScale.litSegments(rpm: 0) == 0, "Stopped engine leaves every segment inactive")
check(SportRPMScale.litSegments(rpm: 7000) == 36 && SportRPMScale.litSegments(rpm: 9000) == 36, "Sport saturates at full display range")
check(SportRPMScale.litSegments(rpm: 3500) == 18, "Sport has a fixed zero-based scale across the full range")
check(SportBackground.restored(nil, customAvailable: false) == .studio, "New Sport appearance defaults to the new studio")
check(SportCar.restored(nil, customAvailable: false) == .photo, "New photo car replaces the old default")
check(SportBackground.restored("unknown", customAvailable: true) == .studio, "Unknown background preferences recover safely")
check(SportCar.restored("unknown", customAvailable: true) == .photo, "Unknown car preferences recover safely")
check(SportBackground.restored("custom", customAvailable: false) == .studio, "Missing custom background never produces a blank scene")
check(SportCar.restored("custom", customAvailable: false) == .photo, "Missing custom car falls back to the new car")
check(SportBackground.restored("custom", customAvailable: true) == .custom, "Existing imported background is restored")
check(SportCar.restored("custom", customAvailable: true) == .custom, "Existing imported car is restored independently")
check(SportBackground.restored("rainbowBridge", customAvailable: false) == .rainbowBridge && SportCar.restored("bronze", customAvailable: false) == .photo, "Removed old car preference migrates to the retained new car without changing background")
check(SportCar.allCases == [.photo, .model3D, .custom], "Photo, 3D development preview and user import remain selectable")
check(SportBackground.portrait.containsCar && !SportBackground.studio.containsCar && !SportBackground.rainbowBridge.containsCar, "Original full photo suppresses duplicate foreground cars")
check(SportCarPresentation().light == 0.70, "Car images start dimmer without changing the source image")
check(SportCarPresentation(scale: 99, rotation: -900, light: -1) == SportCarPresentation(scale: 1.5, rotation: -180, light: 0.2), "Car edits stay within bounded ranges")
check(SportCarPresentation(scale: .nan, rotation: .infinity, light: .nan) == SportCarPresentation(), "Invalid gesture or preference values cannot corrupt the car transform")
let carPresentation = SportCarPresentation(scale: 1.3, rotation: 32, light: 0.43)
check(SportCarPresentation.restored(try! JSONEncoder().encode(carPresentation)) == carPresentation, "Size, rotation and dimming survive saving and reopening")
check(SportCarPresentation.restored(Data("broken".utf8)) == SportCarPresentation(), "Corrupt car presentation preferences recover to safe defaults")
check(SportCarPresentation.restored(Data(#"{"scale":1.3,"rotation":32,"light":0.43}"#.utf8)) == carPresentation, "Pre-position preferences migrate without losing zoom, angle or brightness")
let positionedCar = SportCarPresentation(scale: 1.2, rotation: 10, light: 0.5, positionX: 0.3, positionY: 0.4)
check(SportCarPresentation.restored(try! JSONEncoder().encode(positionedCar)) == positionedCar, "Vehicle position is saved with the complete presentation")
check(SportCarPresentation(positionX: -10, positionY: 10).positionX == 0.05 && SportCarPresentation(positionX: -10, positionY: 10).positionY == 0.95, "Vehicle center remains within the display")
check(SportCarPresentation(positionX: .nan, positionY: .infinity) == SportCarPresentation(), "Invalid drag positions recover safely")

check(OBDProtocol.value(for: .rpm, in: "7E8 04 41 0C 0A FE\r7E9 04 41 0C 0B 18\r>") == 703.5, "Recorded running RPM from 7E8")
check(OBDProtocol.value(for: .rpm, in: "7E8 04 41 0C 00 00\r>") == 0, "Stopped engine is valid zero")
check(OBDProtocol.value(for: .coolant, in: "7E8 03 41 05 83\r>") == 91, "Recorded coolant")
check(OBDProtocol.value(for: .oil, in: "7E8 03 41 5C 7F\r>") == 87, "Recorded oil temperature")
check(OBDProtocol.value(for: .voltage, in: "7E8 04 41 42 31 38\r>") == 12.6, "Recorded module voltage")
check(OBDProtocol.value(for: .intakeTemperature, in: "7E8 03 41 0F 52\r>") == 42, "Recorded intake temperature")
check(OBDProtocol.value(for: .manifoldPressure, in: "7E8 03 41 0B 5D\r>") == 93, "Absolute manifold pressure")
check(OBDProtocol.value(for: .barometricPressure, in: "7E8 03 41 33 66\r>") == 102, "Barometric pressure")
check(abs(OBDProtocol.value(for: .fuelLevel, in: "7E8 03 41 2F 94\r>")! - 58.03921568627451) < 0.001, "Fuel parser retains the standard raw PID percentage")
check(OBDProtocol.value(for: .ambientTemperature, in: "7E8 03 41 46 3A\r>") == 18, "Recorded ambient temperature")
check(OBDProtocol.value(for: .oil, in: "NO DATA\r>") == nil, "Unavailable oil is not zero")
check(OBDProtocol.value(for: .voltage, in: "7E9 04 41 42 31 38\r>") == nil, "Voltage cannot silently switch ECU")
check(OBDProtocol.supportedPIDs(in: "7E8 06 41 40 FE D0 84 10\r>", base: 0x40)?.contains(0x5C) == true, "Discover oil in support page 40")
check(OBDProtocol.supportedPIDs(in: "7E8 06 41 20 A0 07 B0 11\r>", base: 0x20)?.contains(0x2F) == true, "Discover fuel in support page 20")
check(OBDProtocol.supportedPIDs(in: "7E8 06 41 E0 00 00 00 01\r>", base: 0xE0)?.isEmpty == true, "Support bitmap cannot overflow PID byte")
check(!TelemetryReading(value: 90, uptime: 0).isFresh(metric: .oil, focus: .engine, now: 6), "Each metric expires independently")
check(TelemetryReading(value: 0, uptime: 5).isFresh(metric: .speed, focus: .speedometer, now: 5.5), "Fresh zero remains valid")
check(!TelemetryReading(value: 50, uptime: 5).isFresh(metric: .speed, focus: .speedometer, now: 7), "Stale speed is not live")
for focus in [PollingFocus.home, .speedometer, .engine, .vehicle, .retro] {
    var scheduler = PollingScheduler()
    var counts: [VehicleMetric: Int] = [:]
    var now = 0.0
    while now < 60 {
        let next = scheduler.next(at: now, focus: focus, available: Set(VehicleMetric.allCases))!
        now += next.delay
        scheduler.record(next.metric, at: now)
        counts[next.metric, default: 0] += 1
        now += 0.1
    }
    check(VehicleMetric.allCases.allSatisfy { counts[$0, default: 0] > 0 }, "No starvation in \(focus)")
    if focus == .retro {
        check(counts[.rpm, default: 0] >= 150 && counts[.speed, default: 0] >= 150,
              "Retro maintains useful speed/RPM cadence while animating")
        check(counts[.throttlePosition, default: 0] >= 40, "Retro throttle is not left at the former 30-second background rate")
    }
    if focus == .speedometer { check(counts[.speed, default: 0] > counts[.oil, default: 0], "Speed view prioritizes speed") }
    if focus == .engine { check(counts[.rpm, default: 0] > counts[.coolant, default: 0], "Engine view prioritizes RPM") }
    if focus == .speedometer || focus == .engine {
        let rpmRate = Double(counts[.rpm, default: 0]) / 60
        check(rpmRate >= (focus == .engine ? 3 : 1.5), "RPM maintains useful cadence with the full PID catalog in \(focus)")
        print("Synthetic 100 ms request queue / \(focus): RPM \(String(format: "%.2f", rpmRate)) replies/s")
    }
}
var limited = PollingScheduler()
check(limited.next(at: 0, focus: .engine, available: [.oil])?.metric == .oil, "Never request an unsupported PID")
check(limited.next(at: 0, focus: .engine, available: []) == nil, "Empty support set is explicit")
check(DemoTelemetry.values(elapsed: 0, fixedSpeed: 80).count == VehicleMetric.allCases.count, "Demo covers every metric")
check(DemoTelemetry.values(elapsed: 0, fixedSpeed: 80)[.speed] == 80, "Fixed demo speed does not affect transport")

// Transport fixtures below are synthetic except the explicitly recorded vehicle data.
func hex(_ bytes: [UInt8]) -> String { bytes.map { String(format: "%02X", $0) }.joined(separator: " ") }
func bitmap(base: UInt8 = 0, pids: Set<UInt8>) -> [UInt8] {
    var mask: UInt32 = 0
    for pid in pids where Int(pid) > Int(base) && Int(pid) <= Int(base) + 32 {
        mask |= UInt32(1) << (32 - (Int(pid) - Int(base)))
    }
    return [0x41, base] + [24, 16, 8, 0].map { UInt8((mask >> $0) & 255) }
}
func fixture(_ payload: [UInt8], protocol wireProtocol: VehicleProtocol, source: UInt8 = 0x10) -> String {
    switch wireProtocol.family {
    case .can11: return String(format: "%03X ", 0x7E8 + Int(source) - 0x10) + hex([UInt8(payload.count)] + payload) + "\r>"
    case .can29: return String(format: "18 DA F1 %02X ", source) + hex([UInt8(payload.count)] + payload) + "\r>"
    case .iso9141, .kwp:
        let header: [UInt8] = wireProtocol == .iso9141 ? [0x48, 0x6B, source] : [0x80 | UInt8(payload.count), 0xF1, source]
        let data = header + payload
        return hex(data + [data.reduce(UInt8(0)) { $0 &+ $1 }]) + "\r>"
    }
}
func discover(protocol wireProtocol: VehicleProtocol, initial: String, page20: String = "NO DATA\r>",
              page40: String = "NO DATA\r>", configuration: DiagnosticConfiguration = DiagnosticConfiguration(), profile: VerifiedVehicleProfile? = nil) throws -> VehicleDiscovery {
    var discovery = VehicleDiscovery(configuration: configuration, profile: profile)
    var iterations = 0
    while let command = discovery.nextCommand {
        iterations += 1
        precondition(iterations < 20, "Discovery must be bounded")
        let raw: String
        switch command {
        case .identify: raw = "ELM327 v1.4b\r>"
        case .supported: raw = initial
        case .supported20: raw = page20
        case .supported40: raw = page40
        case .protocolNumber: raw = "ATDPN\rA" + wireProtocol.rawValue + "\r>"
        default: raw = command.rawValue + "\rOK\r>"
        }
        try discovery.accept(raw, for: command)
    }
    return discovery
}

for wireProtocol in VehicleProtocol.allCases {
    check(VehicleProtocol.detected(in: "ATDPN\rA\(wireProtocol.rawValue)\r>") == wireProtocol, "Detect automatic protocol \(wireProtocol)")
    check(VehicleProtocol.detected(in: wireProtocol.rawValue + "\r>") == wireProtocol, "Detect explicit protocol \(wireProtocol)")
    let support = fixture(bitmap(pids: [0x05, 0x0C, 0x0D]), protocol: wireProtocol)
    let complete = try discover(protocol: wireProtocol, initial: support)
    check(complete.isComplete && complete.router?.supportedMetrics == [.speed, .rpm, .coolant], "End-to-end setup \(wireProtocol)")
    let router = complete.router!
    let route = router.route(for: .speed)!
    check(router.value(for: route, raw: fixture([0x41, 0x0D, 0], protocol: wireProtocol)) == 0, "Valid stationary zero \(wireProtocol)")
    check(router.value(for: route, raw: fixture([0x41, 0x0D, 120], protocol: wireProtocol)) == 120, "Speed conversion \(wireProtocol)")
    check(router.value(for: route, raw: fixture([0x41, 0x05, 120], protocol: wireProtocol)) == nil, "Wrong PID \(wireProtocol)")
    check(router.value(for: route, raw: fixture([0x7F, 0x01, 0x12], protocol: wireProtocol)) == nil, "Negative reply \(wireProtocol)")
    check(router.value(for: route, raw: fixture([0x41, 0x0D, 120], protocol: wireProtocol, source: 0x11)) == nil, "Never switch ECU silently \(wireProtocol)")
    check(router.route(for: .oil) == nil, "Unsupported oil stays absent \(wireProtocol)")
}
check(VehicleProtocol.detected(in: "A0\r>") == nil, "No active protocol is not a valid detection")
check(VehicleProtocol.detected(in: "AA\r>") == nil, "J1939 is not treated as light-vehicle Mode 01")
check(VehicleProtocol.detected(in: "A6\rA7\r>") == nil, "Ambiguous protocol report rejected")
check(VehicleProtocol.detected(in: "NO DATA\r>") == nil, "Protocol must be explicitly reported")
check(VehicleProtocol.kwpSlow.pollingScale > VehicleProtocol.can11_500.pollingScale, "Slow protocols lower the request budget")

let recorded00 = "7E8 06 41 00 BE 3F A8 13\r7E9 06 41 00 98 18 80 01\r>"
let recorded20 = "7E8 06 41 20 A0 07 B0 11\r>"
let recorded40 = "7E8 06 41 40 FE D0 84 10\r>"
let recordedDiscovery = try discover(protocol: .can11_500, initial: recorded00, page20: recorded20, page40: recorded40)
let recordedRouter = recordedDiscovery.router!
check(recordedRouter.supportedMetrics == Set(VehicleMetric.allCases), "Recorded vehicle advertises all fifteen catalog PIDs (ignition live reply still unverified)")
check(VehicleMetric.allCases.allSatisfy { recordedRouter.route(for: $0)?.source == "7E8" }, "Recorded vehicle retains its original ECU")
let recordedSamples: [VehicleMetric: (String, Double)] = [
    .speed: ("7E8 03 41 0D 00\r>", 0), .rpm: ("7E8 04 41 0C 0A FE\r>", 703.5),
    .coolant: ("7E8 03 41 05 83\r>", 91), .oil: ("7E8 03 41 5C 7F\r>", 87),
    .voltage: ("7E8 04 41 42 31 38\r>", 12.6), .intakeTemperature: ("7E8 03 41 0F 52\r>", 42),
    .manifoldPressure: ("7E8 03 41 0B 5D\r>", 93), .barometricPressure: ("7E8 03 41 33 66\r>", 102),
    .fuelLevel: ("7E8 03 41 2F 94\r>", 58.03921568627451), .ambientTemperature: ("7E8 03 41 46 3A\r>", 18),
    .engineLoad: ("7E8 03 41 04 00\r>", 0), .massAirFlow: ("7E8 04 41 10 00 00\r>", 0),
    .throttlePosition: ("7E8 03 41 11 3E\r>", 62 * 100.0 / 255),
    .acceleratorPosition: ("7E8 03 41 49 25\r>", 37 * 100.0 / 255)
]
for (metric, sample) in recordedSamples {
    check(abs(recordedRouter.value(for: recordedRouter.route(for: metric)!, raw: sample.0)! - sample.1) < 0.0001, "Recorded-vehicle router regression \(metric)")
}
let partial = try discover(protocol: .can11_500, initial: recorded00)
check(partial.router?.route(for: .speed) != nil && partial.router?.route(for: .oil) == nil, "Missing optional support page preserves basic data")
var sourceRouter = DiagnosticRouter(protocol: .can11_500)
let rpmOnly = fixture(bitmap(pids: [0x0C]), protocol: .can11_500)
let speedOnly = fixture(bitmap(pids: [0x0D]), protocol: .can11_500, source: 0x11)
_ = sourceRouter.discover(rpmOnly + "\r" + speedOnly, base: 0)
check(sourceRouter.route(for: .speed)?.source == "7E9" && sourceRouter.route(for: .rpm)?.source == "7E8", "Each metric gets a discovered fixed source")
check(sourceRouter.value(for: sourceRouter.route(for: .speed)!, raw: "7E8 03 41 0D 40\r7E9 03 41 0D 41\r>") == 65, "Selected secondary ECU value is stable")
check(!sourceRouter.discover(fixture(bitmap(base: 0x40, pids: [0x5C]), protocol: .can11_500), base: 0x40), "Unadvertised support page ignored per ECU")
var conflicting = DiagnosticRouter(protocol: .can11_500)
check(!conflicting.discover(rpmOnly + "\r" + fixture(bitmap(pids: [0x0D]), protocol: .can11_500), base: 0), "Conflicting bitmaps from one ECU are not merged")
check(recordedRouter.value(for: recordedRouter.route(for: .speed)!, raw: "7E8 03 41 0D 20\r7E8 03 41 0D 21\r>") == nil, "Conflicting live samples are not guessed")

let padded = "7E8 8 03 41 0D 50 00 00 00 00\r>"
check(recordedRouter.value(for: recordedRouter.route(for: .speed)!, raw: padded) == 80, "CAN DLC and full padding supported")
check(recordedRouter.value(for: recordedRouter.route(for: .speed)!, raw: "7E8 03 41 0D 50 00\r>") == nil, "Partial malformed padding rejected")
check(recordedRouter.value(for: recordedRouter.route(for: .speed)!, raw: "7E8 7 03 41 0D 50 00 00 00 00\r>") == nil, "Wrong DLC rejected")
check(DiagnosticFrameDecoder.frames(in: "7E8 10 14 49 02 01 57 42 41\r>", protocol: .can11_500).isEmpty, "Unimplemented multi-frame reply rejected explicitly")
check(DiagnosticFrameDecoder.frames(in: "41 0D 50\r>", protocol: .can11_500).isEmpty, "Headerless ambiguous data rejected")
let extended = "18DAF110 03 41 0D 50\r>"
check(DiagnosticFrameDecoder.frames(in: extended, protocol: .can29_500).first?.payload == [0x41, 0x0D, 0x50], "Contiguous 29-bit header supported")
check(DiagnosticFrameDecoder.frames(in: extended, protocol: .can11_500).isEmpty, "Wrong transport decoder does not reinterpret bytes")
for wireProtocol in [VehicleProtocol.iso9141, .kwpSlow, .kwpFast] {
    var raw = fixture([0x41, 0x0D, 0x50], protocol: wireProtocol)
    let checksumIndex = raw.index(raw.endIndex, offsetBy: -4)
    raw.replaceSubrange(checksumIndex..<raw.index(raw.endIndex, offsetBy: -2), with: "00")
    check(DiagnosticFrameDecoder.frames(in: raw, protocol: wireProtocol).isEmpty, "Bad K-line checksum rejected \(wireProtocol)")
    check(DiagnosticFrameDecoder.frames(in: fixture([0x41, 0x0D, 0x50], protocol: wireProtocol), protocol: wireProtocol).first?.source == "K:10", "K-line source tracked \(wireProtocol)")
}
let validKWP = fixture([0x41, 0x0D, 0x50], protocol: .kwpFast)
let wrongLengthKWP = validKWP.replacingOccurrences(of: "83 F1", with: "84 F1")
check(DiagnosticFrameDecoder.frames(in: wrongLengthKWP, protocol: .kwpFast).isEmpty, "KWP length mismatch rejected")
var rejectedProtocol = VehicleDiscovery()
do {
    while let command = rejectedProtocol.nextCommand {
        let response = command == .identify ? "ELM327 v1.4b\r>" : (command == .protocolNumber ? "AA\r>" : (command == .supported ? recorded00 : "OK\r>"))
        try rejectedProtocol.accept(response, for: command)
    }
    preconditionFailure("Unsupported protocol entered live mode")
} catch VehicleDiscoveryError.unknownProtocol { checks += 1 }
check(rejectedProtocol.searchAttempts == 1, "A reported unsupported protocol is not guessed or endlessly retried")
var noVehicle = VehicleDiscovery()
do {
    while let command = noVehicle.nextCommand {
        let response = command == .identify ? "ELM327 v1.4b\r>" : (command == .protocolNumber ? "A6\r>" : (command == .supported ? "NO DATA\r>" : "OK\r>"))
        try noVehicle.accept(response, for: command)
    }
    preconditionFailure("Missing initial vehicle reply entered live mode")
} catch VehicleDiscoveryError.missingInitialSupport { checks += 1 }
check(noVehicle.searchAttempts == VehicleDiscovery.maximumSearchAttempts, "Missing vehicle support exhausts a bounded search budget")
for transient in ["A0", "0", "NO DATA"] {
    var handover = VehicleDiscovery()
    var count = 0
    while let command = handover.nextCommand {
        count += 1
        precondition(count < 24, "Handover search must terminate")
        let first = handover.searchAttempts == 1
        let raw: String
        switch command {
        case .identify: raw = "ELM327 v1.4b\r>"
        case .supported: raw = first ? "NO DATA\r>" : recorded00
        case .protocolNumber: raw = "ATDPN\r\(first && transient != "NO DATA" ? transient : "A6")\r>"
        case .supported20, .supported40: raw = "NO DATA\r>"
        default: raw = "OK\r>"
        }
        try handover.accept(raw, for: command)
    }
    check(handover.searchAttempts == 2 && handover.router?.wireProtocol == .can11_500,
          "Transient \(transient) after handover recovers through automatic search")
    check(handover.router?.supportedMetrics.isEmpty == false, "Recovery still requires real supported metrics")
}
var unselected = VehicleDiscovery()
var unselectedCommands = 0
do {
    while let command = unselected.nextCommand {
        unselectedCommands += 1
        precondition(unselectedCommands < 24, "Unselected protocol must not loop forever")
        let raw = command == .identify ? "ELM327 v1.4b\r>" : command == .supported ? "NO DATA\r>" : command == .protocolNumber ? "A0\r>" : "OK\r>"
        try unselected.accept(raw, for: command)
    }
    preconditionFailure("Unselected protocol entered live mode")
} catch VehicleDiscoveryError.unknownProtocol { checks += 1 }
check(unselected.searchAttempts == VehicleDiscovery.maximumSearchAttempts && unselected.router == nil,
      "Exhausted search never publishes a guessed protocol")
check(VehicleProtocol.reportSummary(in: "ATDPN\rA0\r>") == "A0", "Diagnostic retains the short adapter protocol code")
check(!VehicleProtocol.reportSummary(in: "VIN-PRIVATE-EXAMPLE\r>").contains("VIN-PRIVATE"), "Protocol diagnostic hides unrelated payloads")
let anotherVehicle = try discover(protocol: .kwpFast, initial: fixture(bitmap(pids: [0x0C]), protocol: .kwpFast))
check(anotherVehicle.router?.supportedMetrics == [.rpm] && anotherVehicle.router?.route(for: .oil) == nil, "Changing vehicles cannot retain recorded-vehicle capabilities")

let nowVisible = TelemetryVisibility.visible(readings: [.speed: TelemetryReading(value: 0, uptime: 10), .oil: TelemetryReading(value: 90, uptime: 0)],
                                           supported: [.speed, .oil, .rpm], unavailable: [], focus: .engine, now: 10)
check(nowVisible == [.speed], "Hide unsupported, unread and stale data while preserving real zero")
check(TelemetryVisibility.visible(readings: [.oil: TelemetryReading(value: 90, uptime: 10)], supported: [.oil], unavailable: [.oil], focus: .engine, now: 10).isEmpty, "Unavailable PID hidden after failures")
check(TelemetryVisibility.visible(readings: [.rpm: TelemetryReading(value: .nan, uptime: 10)], supported: [.rpm], unavailable: [], focus: .engine, now: 10).isEmpty, "Non-finite data never displayed")
check(TelemetryReading(value: 90, uptime: 0).isFresh(metric: .oil, focus: .speedometer, now: 8, intervalScale: 2), "Freshness follows slow-protocol cadence")
for focus in [PollingFocus.speedometer, .engine, .retro] {
    var slowScheduler = PollingScheduler()
    var visited: Set<VehicleMetric> = []
    var now = 0.0
    while now < 60 {
        let next = slowScheduler.next(at: now, focus: focus, available: Set(VehicleMetric.allCases), intervalScale: 2)!
        now += next.delay
        slowScheduler.record(next.metric, at: now)
        visited.insert(next.metric)
        now += 0.2
    }
    check(visited == Set(VehicleMetric.allCases), "No starvation on slow protocol \(focus)")
}

// A fake private PID validates the extension interface; it is NOT a real vendor PID.
struct FixtureManufacturer: ManufacturerTelemetryHandler {
    let id = "test-only"
    let expected = VerifiedVehicleProfile(id: "fixture.vehicle.v1")
    func reads(for profile: VerifiedVehicleProfile, protocol wireProtocol: VehicleProtocol) -> [ManufacturerRead] {
        guard profile == expected, wireProtocol == .can11_500 else { return [] }
        return [ManufacturerRead(metric: .oil, profile: expected, wireProtocol: wireProtocol,
                                 source: "7E8", request: [0x22, 0x00, 0x01], byteCount: 1)!]
    }
    func decode(_ bytes: [UInt8], for read: ManufacturerRead) -> Double? { Double(bytes[0]) - 40 }
}
let provider = FixtureManufacturer()
var privateRouter = DiagnosticRouter(protocol: .can11_500, profile: provider.expected, manufacturerHandlers: [provider])
_ = privateRouter.discover(rpmOnly, base: 0)
let privateRoute = privateRouter.route(for: .oil)!
check(privateRoute.handler == .manufacturer("test-only") && String(decoding: privateRoute.bytes, as: UTF8.self) == "220001\r", "Private request dispatched through registered handler")
check(privateRouter.value(for: privateRoute, raw: "7E8 04 62 00 01 82\r>") == 90, "Private positive response goes to its own decoder")
check(privateRouter.value(for: privateRoute, raw: "7E8 04 62 00 02 82\r>") == nil, "Wrong private identifier rejected")
check(privateRouter.value(for: privateRoute, raw: "7E9 04 62 00 01 82\r>") == nil, "Private ECU source cannot change")
check(privateRouter.value(for: privateRoute, raw: "7E8 03 7F 22 31\r>") == nil, "Negative private response rejected")
var prefersGeneric = DiagnosticRouter(protocol: .can11_500, profile: provider.expected, manufacturerHandlers: [provider])
_ = prefersGeneric.discover(recorded00, base: 0); _ = prefersGeneric.discover(recorded20, base: 0x20); _ = prefersGeneric.discover(recorded40, base: 0x40)
check(prefersGeneric.route(for: .oil)?.handler == .genericOBD, "Generic data has priority over a private definition")
check(DiagnosticRouter(protocol: .can11_500, manufacturerHandlers: [provider]).route(for: .oil) == nil, "Never infer brand from adapter or CAN address")
check(DiagnosticRouter(protocol: .can11_500, profile: VerifiedVehicleProfile(id: "other"), manufacturerHandlers: [provider]).route(for: .oil) == nil, "Private handler requires exact profile")
check(DiagnosticRouter(protocol: .kwpFast, profile: provider.expected, manufacturerHandlers: [provider]).route(for: .oil) == nil, "Private definitions cannot cross protocols")
check(DiagnosticRouter(protocol: .can11_500, profile: provider.expected, manufacturerHandlers: [provider, provider]).route(for: .oil) == nil, "Ambiguous provider IDs disabled")
check(ManufacturerRead(metric: .oil, profile: provider.expected, wireProtocol: .can11_500, source: "7E8", request: [0x2E, 0, 1], byteCount: 1) == nil, "Write services cannot enter telemetry routing")
let privateDiscovery = try discover(protocol: .can11_500, initial: rpmOnly,
                                   configuration: DiagnosticConfiguration(manufacturerHandlers: [provider]), profile: provider.expected)
check(privateDiscovery.router?.route(for: .oil)?.handler == .manufacturer(provider.id), "Discovery carries the configured private provider into live routing")
check(recordedRouter.supportedMetrics.allSatisfy { recordedRouter.route(for: $0)?.handler == .genericOBD }, "No vendor command introduced on current vehicle")
let privateRegistry = DiagnosticConfiguration(manufacturerHandlers: [provider])
let unconfirmedReconnect = try discover(protocol: .can11_500, initial: rpmOnly, configuration: privateRegistry)
check(unconfirmedReconnect.router?.route(for: .oil) == nil, "Private profiles cannot leak into an unconfirmed next connection")
for (speed, stage, maximum) in [(0, NightPanelScale.Segment.low, 60), (59, .low, 60),
                                 (60, .middle, 100), (61, .middle, 100), (99, .middle, 100),
                                 (100, .high, 260), (101, .high, 260), (260, .high, 260)] {
    check(NightPanelScale.stage(speed: speed) == stage && NightPanelScale.visibleMaximum(speed: speed) == maximum,
          "Three-stage boundary at \(speed)")
}
check(NightPanelScale.segment(forMark: 60) == .low && NightPanelScale.segment(forMark: 100) == .middle,
      "Boundary markings belong to the preceding segment")
check(NightPanelScale.isVisible(.low, speed: 0) && !NightPanelScale.isVisible(.middle, speed: 59) &&
      !NightPanelScale.isVisible(.high, speed: 99), "Unreached segments are hidden")
check([101, 99, 59].map { NightPanelScale.visibleMaximum(speed: $0) } == [260, 100, 60],
      "Slowing down hides later segments again")
check(NightPanelScale.angle(speed: 60) == 145 + 60.0 / 260 * 250,
      "Revealing segments never rescales the needle")

for command in OBDCommand.initialization + [.supported20, .supported40] {
    check(ReadOnlyRequestPolicy.allows(command: command, bytes: command.bytes), "Allowed adapter/setup request \(command)")
    check(!ReadOnlyRequestPolicy.allows(command: command, bytes: Data("04\r".utf8)), "Reject substituted clear-code bytes \(command)")
}
for metric in VehicleMetric.allCases {
    let route = recordedRouter.route(for: metric)!
    check(ReadOnlyRequestPolicy.allows(route: route, bytes: route.bytes), "Allow recorded vehicle read \(metric)")
}
let forgedClear = TelemetryRoute(metric: .speed, source: "7E8", handler: .genericOBD,
                                 request: [0x04], manufacturerRead: nil)
check(!ReadOnlyRequestPolicy.allows(route: forgedClear, bytes: forgedClear.bytes), "A forged route cannot clear DTCs")
let forgedWrite = TelemetryRoute(metric: .oil, source: "7E8", handler: .manufacturer("test-only"),
                                 request: [0x2E, 0, 1], manufacturerRead: privateRoute.manufacturerRead)
check(!ReadOnlyRequestPolicy.allows(route: forgedWrite, bytes: forgedWrite.bytes), "A forged private route cannot write a DID")
check(ReadOnlyRequestPolicy.allows(route: privateRoute, bytes: privateRoute.bytes), "Allow an exact registered read definition")
check(!ReadOnlyRequestPolicy.allows(command: .supported, route: privateRoute, bytes: privateRoute.bytes), "Ambiguous pending request rejected")
check(!ReadOnlyRequestPolicy.allows(bytes: Data("ATMA\r".utf8)), "No arbitrary monitoring or sleep command can be sent")

var flapping = ReconnectBudget()
for (index, expected) in [1.0, 2, 4, 8, 10].enumerated() {
    check(flapping.nextDelay() == expected, "Bounded reconnect delay \(index)")
    flapping.recordValidReply(at: Double(index) * 2)
    flapping.recordValidReply(at: Double(index) * 2 + 0.1)
    check(flapping.attempts == index + 1, "One successful reply cannot reset reconnect attempts")
    flapping.connectionEnded()
}
check(flapping.nextDelay() == nil, "Five brief successful reconnects cannot create an infinite loop")
var recovered = ReconnectBudget()
_ = recovered.nextDelay()
recovered.recordValidReply(at: 100)
recovered.recordValidReply(at: 129.9)
check(recovered.attempts == 1, "Wait for a full stable interval before resetting retries")
recovered.recordValidReply(at: 130)
check(recovered.attempts == 0 && recovered.nextDelay() == 1, "Stable operation restores the retry budget")

// Six hours of simulated sampling, not a six-hour real vehicle or device test.
var longRate = ResponseRate()
var latestReadings: [VehicleMetric: TelemetryReading] = [:]
var reusableBuffer = OBDResponseBuffer()
let firstChunk = Data("7E8 03 ".utf8)
let secondChunk = Data("41 0D 00\r>".utf8)
for tick in 0..<(6 * 60 * 60 * 10) {
    let now = Double(tick) / 10
    _ = longRate.record(at: now)
    let metric = VehicleMetric.allCases[tick % VehicleMetric.allCases.count]
    latestReadings[metric] = TelemetryReading(value: Double(tick % 256), uptime: now)
    _ = try reusableBuffer.append(firstChunk)
    _ = try reusableBuffer.append(secondChunk)
}
check(latestReadings.count == VehicleMetric.allCases.count, "Six-hour sampling keeps one value per metric, not history")
check(longRate.sampleCount <= ResponseRate.maximumSamples, "Six-hour rate window stays bounded")
check(reusableBuffer.bufferedByteCount == 0, "Completed replies leave no accumulated response data")
for _ in 0..<1000 { _ = longRate.record(at: 21600) }
check(longRate.sampleCount == ResponseRate.maximumSamples, "Rate storage has a hard cap even for duplicate timestamps")
var protectedBuffer = OBDResponseBuffer()
_ = try protectedBuffer.append(Data(repeating: 0x41, count: OBDResponseBuffer.maximumBytes))
do {
    _ = try protectedBuffer.append(Data([0x41]))
    preconditionFailure("Overflow was not rejected")
} catch OBDProtocolError.oversizedResponse {
    check(protectedBuffer.bufferedByteCount == OBDResponseBuffer.maximumBytes, "Oversize data rejected before allocation into the buffer")
}
let newMetrics: Set<VehicleMetric> = [.engineLoad, .massAirFlow, .throttlePosition, .acceleratorPosition]
for wireProtocol in VehicleProtocol.allCases {
    let discovered = try discover(protocol: wireProtocol,
        initial: fixture(bitmap(pids: [0x04, 0x10, 0x11, 0x20]), protocol: wireProtocol),
        page20: fixture(bitmap(base: 0x20, pids: [0x40]), protocol: wireProtocol),
        page40: fixture(bitmap(base: 0x40, pids: [0x49]), protocol: wireProtocol))
    let routed = discovered.router!
    check(routed.supportedMetrics == newMetrics, "Four extra readings are capability-gated on \(wireProtocol)")
    check(routed.value(for: routed.route(for: .massAirFlow)!, raw: fixture([0x41, 0x10, 0x01, 0xF4], protocol: wireProtocol)) == 5,
          "MAF converts to g/s on \(wireProtocol)")
    check(routed.value(for: routed.route(for: .engineLoad)!, raw: fixture([0x41, 0x04, 0xFF], protocol: wireProtocol)) == 100,
          "Full load converts to percent on \(wireProtocol)")
    check(routed.value(for: routed.route(for: .throttlePosition)!, raw: fixture([0x41, 0x11, 0], protocol: wireProtocol)) == 0,
          "Zero throttle remains a valid measurement on \(wireProtocol)")
    check(routed.value(for: routed.route(for: .acceleratorPosition)!, raw: fixture([0x41, 0x49, 0xFF], protocol: wireProtocol)) == 100,
          "Accelerator D uses its own PID on \(wireProtocol)")
    check(routed.value(for: routed.route(for: .massAirFlow)!, raw: fixture([0x41, 0x10, 0xFF], protocol: wireProtocol)) == nil,
          "Truncated MAF reply rejected on \(wireProtocol)")
}
check(OBDProtocol.value(for: .massAirFlow, payload: [0x41, 0x10, 0xFF, 0xFF]) == 655.35, "MAF two-byte upper limit")
check(VehicleMetric.massAirFlow.format(5) == "5.00" && VehicleMetric.massAirFlow.unit == "g/s", "MAF preserves actual hundredth resolution")
check(VehicleMetric.throttlePosition.format(62 * 100.0 / 255) == "24.3", "Position shows meaningful decimal precision")
check(TelemetryVisibility.visible(readings: [.massAirFlow: TelemetryReading(value: 0, uptime: 100)],
                                 supported: [.massAirFlow], unavailable: [], focus: .engine, now: 100) == [.massAirFlow],
      "A real zero MAF is not hidden")

let gauge = CalculatedMetric.manifoldGaugePressure
func gaugeSample(map: Double = 93, baro: Double = 102, mapTime: Double = 100, baroTime: Double = 100) -> TelemetryReading? {
    gauge.reading(from: [.manifoldPressure: TelemetryReading(value: map, uptime: mapTime),
                         .barometricPressure: TelemetryReading(value: baro, uptime: baroTime)],
                  focus: .engine, now: 100)
}
check(abs(gaugeSample()!.value + 0.09) < 0.000001, "Recorded idle pressures derive negative manifold gauge pressure")
check(gaugeSample(map: 202)!.value == 1, "Synthetic boosted pressure converts kPa to bar")
check(gaugeSample(map: 102)!.value == 0 && gauge.format(0) == "+0.00", "Atmospheric manifold yields a valid zero")
check(gaugeSample(map: 255) == nil, "Do not display saturated standard MAP as the real boost")
check(gaugeSample(map: .nan) == nil && gaugeSample(baro: .infinity) == nil, "Non-finite pressure cannot become boost")
check(gaugeSample(baro: 0) == nil && gaugeSample(map: -1) == nil, "Physically invalid pressure dependencies rejected")
check(gaugeSample(mapTime: 94) == nil, "Stale manifold sample hides the calculated tile")
check(gaugeSample(baroTime: 74) == nil, "Stale barometric sample hides the calculated tile")
check(gaugeSample(baroTime: 80)?.uptime == 80, "Calculated reading keeps the oldest source timestamp")
check(gauge.reading(from: [.manifoldPressure: TelemetryReading(value: 100, uptime: 100)], focus: .engine, now: 100) == nil,
      "Missing barometric data never gets a fixed sea-level fallback")
check(gauge.dependencies == [.manifoldPressure, .barometricPressure], "Calculated metric declares both source dependencies")
check(gauge.title.contains("计算") && gauge.unit == "bar", "Display labels the calculation and its unit")
for focus in [PollingFocus.home, .speedometer, .engine, .vehicle, .retro] {
    let desired = VehicleMetric.allCases.reduce(0.0) { $0 + 1 / $1.interval(in: focus) }
    check(desired <= 10.0001, "Expanded catalog fits the unchanged CAN request budget in \(focus)")
    check(desired / VehicleProtocol.kwpSlow.pollingScale <= 5.0001, "Expanded catalog fits the slow protocol budget in \(focus)")
}
// Synthetic PID 0E fixtures: the recorded car advertises support, but no live reply has been captured yet.
for wireProtocol in VehicleProtocol.allCases {
    let ignitionDiscovery = try discover(protocol: wireProtocol,
        initial: fixture(bitmap(pids: [0x0E]), protocol: wireProtocol))
    let ignitionRouter = ignitionDiscovery.router!
    check(ignitionRouter.supportedMetrics == [.ignitionAdvance], "Ignition uses discovered capability on \(wireProtocol)")
    let ignitionRoute = ignitionRouter.route(for: .ignitionAdvance)!
    for (byte, expected) in [(UInt8(0), -64.0), (128, 0.0), (129, 0.5), (255, 63.5)] {
        check(ignitionRouter.value(for: ignitionRoute,
            raw: fixture([0x41, 0x0E, byte], protocol: wireProtocol)) == expected,
            "Ignition signed scaling byte \(byte) on \(wireProtocol)")
    }
    check(ignitionRouter.value(for: ignitionRoute, raw: "NO DATA\r>") == nil, "Missing ignition reply stays absent on \(wireProtocol)")
    check(ignitionRouter.value(for: ignitionRoute, raw: fixture([0x41, 0x0E], protocol: wireProtocol)) == nil,
          "Truncated ignition reply rejected on \(wireProtocol)")
    check(ignitionRouter.value(for: ignitionRoute, raw: fixture([0x7F, 0x01, 0x12], protocol: wireProtocol)) == nil,
          "Negative ignition reply rejected on \(wireProtocol)")
}
check(VehicleMetric.ignitionAdvance.format(-0.5) == "-0.5" && VehicleMetric.ignitionAdvance.unit == "°",
      "Ignition preserves half-degree resolution and negative sign")
check(anotherVehicle.router?.route(for: .ignitionAdvance) == nil, "Unsupported ignition has no polling route")
func ignitionVisibility(_ reading: TelemetryReading?, supported: Set<VehicleMetric> = [.ignitionAdvance],
                        unavailable: Set<VehicleMetric> = []) -> Bool {
    TelemetryVisibility.visible(readings: reading.map { [.ignitionAdvance: $0] } ?? [:],
        supported: supported, unavailable: unavailable, focus: .engine, now: 100).contains(.ignitionAdvance)
}
check(!ignitionVisibility(nil), "Ignition stays hidden until a valid reading arrives")
check(ignitionVisibility(TelemetryReading(value: 0, uptime: 100)), "Real zero ignition remains visible")
check(ignitionVisibility(TelemetryReading(value: -5.5, uptime: 100)), "Negative ignition remains visible")
check(!ignitionVisibility(TelemetryReading(value: 10, uptime: 90)), "Stale ignition is hidden")
check(!ignitionVisibility(TelemetryReading(value: 10, uptime: 100), supported: []), "Unadvertised ignition is hidden")
check(!ignitionVisibility(TelemetryReading(value: 10, uptime: 100), unavailable: [.ignitionAdvance]), "Unavailable ignition is hidden")

// Physics-shaped demo checks: road speed is continuous across gear changes,
// while engine RPM drops on upshifts and rises on rev-matched downshifts.
check(DemoTelemetry.driveState(elapsed: 0, fixedSpeed: nil).rpm == 0, "Auto demo begins with an unstarted engine")
check(DemoTelemetry.driveState(elapsed: 0.75, fixedSpeed: nil).rpm > 1000, "Start-up includes a brief engine flare")
check(DemoTelemetry.driveState(elapsed: 3, fixedSpeed: nil).gear == 0 && DemoTelemetry.driveState(elapsed: 3, fixedSpeed: nil).rpm == 850, "Idle in neutral before launch")
let demoUpTimes = [7.0, 10, 13, 17, 23]
for (index, time) in demoUpTimes.enumerated() {
    let before = DemoTelemetry.driveState(elapsed: time - 0.01, fixedSpeed: nil)
    let after = DemoTelemetry.driveState(elapsed: time + 0.45, fixedSpeed: nil)
    check(before.gear == index + 1 && after.gear == index + 2, "Sequential upshift \(index + 1) to \(index + 2)")
    check(after.rpm < before.rpm - 400 && after.speed >= before.speed, "Upshift lowers RPM without reversing road speed")
}
for (index, time) in [48.0, 53, 58, 62, 66].enumerated() {
    let before = DemoTelemetry.driveState(elapsed: time - 0.01, fixedSpeed: nil)
    let after = DemoTelemetry.driveState(elapsed: time + 0.45, fixedSpeed: nil)
    check(before.gear == 6 - index && after.gear == 5 - index, "Sequential downshift during braking")
    check(after.rpm > before.rpm + 250 && after.speed <= before.speed, "Rev-matched downshift raises RPM while slowing")
}
let cruiseA = DemoTelemetry.driveState(elapsed: 33, fixedSpeed: nil)
let cruiseB = DemoTelemetry.driveState(elapsed: 37, fixedSpeed: nil)
check(cruiseA.gear == 6 && cruiseA.speed == 200 && cruiseA.rpm == cruiseB.rpm, "Sixth-gear high-speed cruise remains stable")
check(DemoTelemetry.driveState(elapsed: 71, fixedSpeed: nil).speed == 0 && DemoTelemetry.driveState(elapsed: 71, fixedSpeed: nil).gear == 0, "Stop and return to neutral")
check(DemoTelemetry.driveState(elapsed: DemoTelemetry.cycleDuration, fixedSpeed: nil).rpm == 0, "Complete driving cycle loops cleanly")
var previousDemoFrame = DemoTelemetry.driveState(elapsed: 0, fixedSpeed: nil)
var maxRPMJump = 0.0
for sample in 1...7400 {
    let time = Double(sample) / 100
    let frame = DemoTelemetry.driveState(elapsed: time, fixedSpeed: nil)
    precondition(frame.rpm.isFinite && (0...6900).contains(frame.rpm) && (0...6).contains(frame.gear))
    maxRPMJump = max(maxRPMJump, abs(frame.rpm - previousDemoFrame.rpm))
    previousDemoFrame = frame
}
check(maxRPMJump < 100, "Shifts blend smoothly rather than teleporting engine RPM")
check(DemoTelemetry.driveState(elapsed: 10, fixedSpeed: 80).gear == 5 && DemoTelemetry.driveState(elapsed: 10, fixedSpeed: 80).speed == 80, "Fixed-speed preview chooses a consistent cruise gear")
check(DemoTelemetry.driveState(elapsed: .nan, fixedSpeed: nil).rpm.isFinite, "Invalid demo elapsed time stays finite")

// Visual motion never substitutes an inferred brake signal for a measured PID.
check(SportCar.restored("model3D", customAvailable: false) == .model3D, "3D choice restores offline without custom photos")
var motion = SportCarMotion()
motion.receive(speed: 36, time: 10)
motion.advance(dt: 0.1, time: 10.1)
check(abs(motion.wheelAngle - (10 / SportCarMotion.wheelRadius * 0.1)) < 0.00001, "Wheel angular speed follows metres per second and radius")
check(!motion.braking, "First speed sample cannot imply braking")
motion.receive(speed: 30, time: 10.2)
check(motion.braking, "Sustained deceleration can light the estimated brake visual")
motion.advance(dt: 0.1, time: 10.8)
check(!motion.braking, "Brake estimate expires instead of staying latched")
motion.receive(speed: 30, time: 10.2)
let beforeStale = motion.wheelAngle
motion.advance(dt: 0.1, time: 12)
check(motion.wheelAngle == beforeStale && !motion.braking, "Repeated UI renders do not refresh an old sample; stale speed stops animation")
motion.receive(speed: nil, time: 12.1)
motion.advance(dt: 0.1, time: 12.2)
check(motion.wheelAngle == beforeStale && !motion.braking, "Missing speed clears brake and wheel motion")
motion.receive(speed: 100, time: 20)
motion.receive(speed: 10, time: 23)
check(!motion.braking, "Speed change across telemetry gap is not a braking event")
for invalid in [Double.nan, Double.infinity, -1, 301] {
    motion.receive(speed: invalid, time: 24)
    motion.advance(dt: 0.1, time: 24.1)
    check(!motion.braking && motion.wheelAngle.isFinite, "Invalid speeds leave finite geometry and no brake indication")
}
motion.receive(speed: 0, time: 25)
let stoppedAngle = motion.wheelAngle
motion.advance(dt: 0.1, time: 25.1)
check(motion.wheelAngle == stoppedAngle, "Stopped wheels stay stopped")

check(SportCar.selectedAfterOwnerModelUpgrade("photo", customAvailable: false, alreadyMigrated: false) == .model3D, "Built-in car upgrades to the new owner 3D asset once")
check(SportCar.selectedAfterOwnerModelUpgrade("custom", customAvailable: true, alreadyMigrated: false) == .custom, "Owner model upgrade preserves imported-car selection")
check(SportCar.selectedAfterOwnerModelUpgrade("photo", customAvailable: false, alreadyMigrated: true) == .photo, "User can choose the photo again after the upgrade")
check(SportCar.selectedAfterOwnerModelUpgrade("custom", customAvailable: false, alreadyMigrated: false) == .model3D, "Missing imported file can recover to the new built-in model")

check(SportOrbit.boundedPitch(.pi) == .pi / 6, "Legacy steep camera angles are capped at thirty degrees")
check(SportOrbit.boundedPitch(-1) == 0, "Vertical view cannot move under the vehicle")
check(SportOrbit.boundedPitch(.nan) == SportOrbit.defaultPitch, "Invalid saved pitch restores a useful default")
check(abs(SportOrbit.normalizedYaw(10 * .pi + 0.3) - 0.3) < 0.000001, "Horizontal orbit wraps freely across multiple turns")
check(abs(SportOrbit.normalizedYaw(-10 * .pi - 0.3) + 0.3) < 0.000001, "Negative horizontal turns wrap without overflowing the angle slider")
check(SportOrbit.normalizedYaw(.infinity) == SportOrbit.defaultYaw, "Invalid horizontal angle stays finite")
let orbitStart = 0.4
check(abs(SportOrbit.horizontalDrag(start: orbitStart, translation: 700, width: 400) - orbitStart) < 0.000001, "A full horizontal drag cycle returns to the same view")
check(SportOrbit.verticalDrag(start: 0.2, translation: -1000, height: 220) == .pi / 6, "Two-finger upward motion saturates at thirty degrees")
check(SportOrbit.verticalDrag(start: 0.2, translation: 1000, height: 220) == 0, "Two-finger downward motion stops at eye level")
check(SportOrbit.verticalDrag(start: 0.2, translation: -10, height: 220) > 0.2, "Two-finger upward motion increases the viewing elevation")
check(SportOrbit.horizontalDrag(start: 0.4, translation: .nan, width: 400) == SportOrbit.normalizedYaw(0.4), "Invalid gesture coordinates cannot corrupt horizontal orbit")
check(SportOrbit.verticalDrag(start: 0.2, translation: 10, height: .nan) == 0.2, "Invalid view size leaves elevation unchanged")

var showcase = SportTurntable()
for _ in 0..<900 { showcase.advance(dt: 1.0 / 30, dragging: false) }
check(abs(showcase.angle) < 0.000001, "Showcase completes one centred revolution in thirty seconds")
showcase.swipe(velocity: -5000, width: 400)
check(showcase.speed == -SportTurntable.maxSpeed, "Reverse swipe is bounded and reverses showcase direction")
showcase.advance(dt: 0.1, dragging: true)
check(showcase.angle < 0, "Reverse drag advances the model backwards")
for _ in 0..<300 { showcase.advance(dt: 1.0 / 30, dragging: false) }
check(abs(showcase.speed + SportTurntable.baseSpeed) < 0.001, "Release restores constant speed while retaining reverse direction")
let beforeInvalidSwipe = showcase.speed
showcase.swipe(velocity: .nan, width: 400)
check(showcase.speed == beforeInvalidSwipe, "Invalid gesture cannot corrupt showcase speed")
let beforeInvalidTime = showcase.angle
showcase.advance(dt: .infinity, dragging: false)
check(showcase.angle == beforeInvalidTime, "Invalid frame timing cannot corrupt showcase angle")
showcase.restoreSpeed()
check(showcase.speed == SportTurntable.baseSpeed, "Reset restores default speed and direction without jumping angle")
var fastFrames = SportTurntable(), slowFrames = SportTurntable()
fastFrames.swipe(velocity: 400, width: 400); slowFrames.swipe(velocity: 400, width: 400)
for _ in 0..<60 { fastFrames.advance(dt: 1.0 / 60, dragging: false) }
for _ in 0..<15 { slowFrames.advance(dt: 1.0 / 15, dragging: false) }
check(abs(fastFrames.angle - slowFrames.angle) < 0.000001, "Showcase inertia is independent of display frame rate")


// Engine motion is a bounded visual model driven by real sample clocks.
func motorInput(_ rpm: Double?, _ time: Double, throttle: Double? = 24,
                gear: Int? = nil, demo: Bool = false, age: Double = 1) -> RetroEngineInput {
    RetroEngineInput(rpm: rpm, rpmTime: time, rpmMaximumAge: age,
                     throttle: throttle, throttleTime: time, throttleMaximumAge: 5,
                     demoGear: gear, isDemo: demo)
}
check(RetroEngineMotion.visualRevolutionsPerSecond(rpm: 0) == 0, "Stopped engine has no belt speed")
check(RetroEngineMotion.visualRevolutionsPerSecond(rpm: 6000) > RetroEngineMotion.visualRevolutionsPerSecond(rpm: 850), "Visual belt speed rises with RPM")
check(RetroEngineMotion.visualRevolutionsPerSecond(rpm: 16000) < 6, "High-RPM display speed is bounded to limit aliasing")
var motor = RetroEngineMotion()
motor.receive(motorInput(850, 10), now: 10)
check(motor.impulse == .none, "Connecting to an already-running engine does not invent a start event")
motor.advance(dt: 0.1, now: 10.1)
check(motor.pulleyAngles[0] > 0 && motor.beltPhase > 0, "Valid RPM drives both pulley faces and belt ribs")
check(motor.pulleyAngles[1] > motor.pulleyAngles[0], "Accessory pulley follows its visual radius ratio")
check(motor.throttle == 0.24, "Throttle pose consumes its own absolute position channel")
let oldFaces = motor.pulleyAngles
motor.receive(motorInput(850, 10), now: 11.1)
motor.advance(dt: 0.1, now: 11.1)
check(motor.rpm == 0 && motor.pulleyAngles == oldFaces && motor.offsetX == 0 && motor.hoseFlex == 0,
      "Repeated redraws cannot keep an old RPM sample moving")
motor.receive(motorInput(0, 12), now: 12)
motor.receive(motorInput(150, 12.1), now: 12.1)
motor.receive(motorInput(500, 12.2), now: 12.2)
check(motor.impulse == .startup, "Gradual cranking through intermediate RPM triggers one start impulse")
motor.advance(dt: 0.03, now: 12.23)
check(motor.impulseStrength > 0 && abs(motor.offsetX) <= 4 && abs(motor.rotation) < 1.6,
      "Startup body rock stays small and bounded")
for sample in 1...60 {
    let t = 12.23 + Double(sample) / 30
    motor.receive(motorInput(850, t), now: t)
    motor.advance(dt: 1.0 / 30, now: t)
}
check(motor.impulse == .none && motor.impulseStrength == 0, "Start impulse decays instead of continuously rocking the engine")
check(abs(motor.offsetX) < 0.4 && abs(motor.hoseFlex) <= 3.5, "Steady-running body and hose motion remain subtle")
var gapMotor = RetroEngineMotion()
gapMotor.receive(motorInput(0, 0), now: 0)
gapMotor.receive(motorInput(900, 5), now: 5)
gapMotor.receive(motorInput(900, 5.1), now: 5.1)
check(gapMotor.impulse == .none, "Sample gaps cannot turn an old zero into a new startup")
var shiftMotor = RetroEngineMotion()
shiftMotor.receive(motorInput(3200, 20, gear: 1, demo: true), now: 20)
shiftMotor.receive(motorInput(3100, 20.1, gear: 2, demo: true), now: 20.1)
check(shiftMotor.impulse == .demoShift, "Explicit demo gear changes trigger a shift impulse")
var liveMotor = RetroEngineMotion()
liveMotor.receive(motorInput(900, 20, gear: 1), now: 20)
liveMotor.receive(motorInput(910, 20.1, gear: 2), now: 20.1)
check(liveMotor.impulse == .none, "Demo gear fields are ignored outside demo mode")
liveMotor.receive(motorInput(2500, 20.3), now: 20.3)
check(liveMotor.impulse == .rpmTransient, "Large real RPM change is classified as a transient, not a detected gear")
liveMotor.advance(dt: 0.03, now: 20.33, reducedMotion: true)
check(liveMotor.offsetX == 0 && liveMotor.offsetY == 0 && liveMotor.rotation == 0 && liveMotor.hoseFlex == 0 && liveMotor.impulse == .none,
      "Reduce Motion suppresses all vibration and transient shaking")
let reducedAngles = liveMotor.pulleyAngles
liveMotor.advance(dt: 0.1, now: 20.43, reducedMotion: true)
check(liveMotor.pulleyAngles == reducedAngles, "Reduce Motion also stops rotating textures")
liveMotor.receive(motorInput(2500, 20.5, throttle: 90), now: 20.5)
liveMotor.advance(dt: 0.1, now: 20.6)
check((liveMotor.throttle ?? 0) > 0.24 && (liveMotor.throttle ?? 1) < 0.9, "Throttle position changes smoothly, not from the accelerator pedal")
liveMotor.receive(motorInput(2500, 20.7, throttle: nil), now: 20.7)
check(liveMotor.throttle == nil, "Missing throttle never falls back to fake movement")
let beforeGap = liveMotor.pulleyAngles
liveMotor.advance(dt: 12, now: 20.8)
check(liveMotor.pulleyAngles == beforeGap && liveMotor.impulse == .none, "Background-sized frame gaps do not integrate a rotation backlog")
liveMotor.receive(motorInput(nil, 21, throttle: nil), now: 21)
check(liveMotor.rpm == 0 && liveMotor.offsetX == 0 && liveMotor.throttle == nil && liveMotor.impulse == .none,
      "Ending simulation or disconnecting clears every movement source")
for bad in [Double.nan, .infinity, -1, 17000] {
    liveMotor.receive(motorInput(bad, 22), now: 22)
    liveMotor.advance(dt: 0.1, now: 22.1)
    check(liveMotor.rpm == 0 && liveMotor.pulleyAngles.allSatisfy(\.isFinite), "Invalid RPM never corrupts animation transforms")
}
var longMotor = RetroEngineMotion()
var starts = 0, shiftsSeen = 0, previousImpulse = RetroEngineMotion.Impulse.none
for frame in 0..<22200 { // ten demo cycles at 30 fps, not a real-vehicle endurance test
    let t = Double(frame) / 30
    if frame.isMultiple(of: 3) {
        let d = DemoTelemetry.driveState(elapsed: t, fixedSpeed: nil)
        let values = DemoTelemetry.values(elapsed: t, drive: d)
        longMotor.receive(motorInput(d.rpm, t, throttle: values[.throttlePosition], gear: d.gear, demo: true), now: t)
    }
    longMotor.advance(dt: 1.0 / 30, now: t)
    if longMotor.impulse != previousImpulse {
        if longMotor.impulse == .startup { starts += 1 }
        if longMotor.impulse == .demoShift { shiftsSeen += 1 }
    }
    previousImpulse = longMotor.impulse
    precondition(longMotor.pulleyAngles.count == 4 && longMotor.pulleyAngles.allSatisfy { $0.isFinite && $0 >= 0 && $0 < 2 * .pi })
    precondition(longMotor.offsetX.isFinite && abs(longMotor.offsetX) < 4 && abs(longMotor.rotation) < 1.6)
}
check(starts == 10 && shiftsSeen == 100, "Ten automatic cycles reproduce starts and all ten demo shifts without accumulating events")
check(longMotor.beltPhase >= 0 && longMotor.beltPhase < 18 && longMotor.vibrationPhase < 2 * .pi,
      "Long animation keeps phases bounded instead of accumulating samples")

// Readout interpolation must improve presentation without inventing sensor data.
func readout(_ value: Double?, _ time: Double, demo: Bool = false) -> RetroReadoutSample {
    RetroReadoutSample(value: value, time: time, maximumAge: 1, isDemo: demo)
}
var dial = RetroReadoutTransition()
dial.receive(readout(1000, 0), now: 0)
check(dial.value(at: 0) == 1000, "First reading displays directly without inventing a zero ramp")
dial.receive(readout(4000, 0.25), now: 0.25)
check(dial.value(at: 0.25) == 1000, "New target preserves the current visible value at the update boundary")
check(abs((dial.value(at: 0.34) ?? 0) - 2500) < 0.001, "Dial interpolates between received readings at intermediate display frames")
check(dial.value(at: 0.50) == 4000 && dial.value(at: 0.9) == 4000, "Dial reaches received target and never extrapolates beyond it")
dial.receive(readout(2000, 0.35), now: 0.35)
let lower = dial.value(at: 0.4) ?? 0
check(lower >= 2000 && lower <= 2700, "Rapid reversal stays between current display and new target")
check(dial.value(at: 0.4, reducedMotion: true) == 2000, "Reduce Motion bypasses presentation interpolation")
check(dial.value(at: 1.36) == nil, "High refresh rendering never extends the raw sample expiry")
dial.receive(readout(nil, 2), now: 2)
check(dial.value(at: 2) == nil, "Disconnect immediately blanks interpolated reading")
dial.receive(readout(700, 3, demo: true), now: 3)
check(dial.value(at: 3) == 700, "Demo/live context changes cannot blend old session readings")
for bad in [Double.nan, Double.infinity, -1] {
    dial.receive(readout(bad, 4), now: 4)
    check(dial.value(at: 4) == nil, "Nonfinite or negative readout input stays absent")
}
var dial30 = RetroReadoutTransition(), dial60 = RetroReadoutTransition()
for t in [0.0, 0.25] {
    let sample = readout(t == 0 ? 1000 : 5000, t)
    dial30.receive(sample, now: t); dial60.receive(sample, now: t)
}
for i in 0..<30 { _ = dial30.value(at: Double(i) / 30) }
for i in 0..<60 { _ = dial60.value(at: Double(i) / 60) }
check(dial30.value(at: 0.4) == dial60.value(at: 0.4), "Interpolation depends on time rather than frame count")
let startValve = DemoTelemetry.throttlePosition(elapsed: 0, drive: DemoTelemetry.driveState(elapsed: 0, fixedSpeed: nil))
let crankingValve = DemoTelemetry.throttlePosition(elapsed: 0.55, drive: DemoTelemetry.driveState(elapsed: 0.55, fixedSpeed: nil))
let idleValve = DemoTelemetry.throttlePosition(elapsed: 2, drive: DemoTelemetry.driveState(elapsed: 2, fixedSpeed: nil))
check(startValve == 0 && crankingValve > idleValve && idleValve > 0, "Demo opens the same plate during start, then settles to a small idle opening")
let liftValve = DemoTelemetry.throttlePosition(elapsed: 7, drive: DemoTelemetry.driveState(elapsed: 7, fixedSpeed: nil))
let acceleratingValve = DemoTelemetry.throttlePosition(elapsed: 6.5, drive: DemoTelemetry.driveState(elapsed: 6.5, fixedSpeed: nil))
check(liftValve < acceleratingValve, "Explicit demo upshift includes a brief throttle lift")
var boundedThrottle = true
for frame in 0..<4440 {
    let t = Double(frame) / 60
    let value = DemoTelemetry.throttlePosition(elapsed: t, drive: DemoTelemetry.driveState(elapsed: t, fixedSpeed: nil))
    boundedThrottle = boundedThrottle && value.isFinite && (0...100).contains(value)
}
check(boundedThrottle, "Complete demo throttle cycle stays in the valid percentage range")

// 2D Retro car effects use actual speed sample clocks, never a second OBD session.
func carInput(_ speed: Double?, _ time: Double, gear: Int? = nil, demo: Bool = false) -> RetroCarInput {
    RetroCarInput(speed: speed, time: time, maximumAge: 1, demoGear: gear, isDemo: demo)
}
check(RetroCarMotion.visualWheelRate(speed: 0) == 0, "Stopped car has stationary wheel visuals")
check(RetroCarMotion.visualWheelRate(speed: 120) > RetroCarMotion.visualWheelRate(speed: 20), "Visual wheel rate increases with speed")
check(abs(RetroCarMotion.visualWheelRate(speed: 36) - 10 / (2 * .pi * 0.31)) < 0.00001, "Wheel rate derives from speed and a representative tyre radius")
check(RetroCarMotion.wheelBlur(speed: 0) == 0 && RetroCarMotion.wheelBlur(speed: 12) == 0, "Low-speed wheels keep their spoke design")
check(RetroCarMotion.wheelBlur(speed: 30) > 0 && RetroCarMotion.wheelBlur(speed: 30) < 1, "Mid-speed wheel blur blends progressively")
check(RetroCarMotion.wheelBlur(speed: 45) == 1 && RetroCarMotion.wheelBlur(speed: 150) == 1, "Road-speed wheels suppress crisp spokes before visible aliasing")
check(RetroCarMotion.wheelBlur(speed: .nan) == 0 && RetroCarMotion.wheelBlur(speed: -1) == 0, "Invalid blur input stays finite")
var car = RetroCarMotion()
car.receive(carInput(50, 10, gear: 2, demo: true), now: 10)
car.advance(dt: 0.1, now: 10.1)
check(car.wheelAngle > 0 && car.windOpacity > 0 && car.shiftStrength == 0, "First speed reading animates wheels and air without inventing a shift")
car.receive(carInput(51, 10.2, gear: 3, demo: true), now: 10.2)
car.advance(dt: 0.05, now: 10.25)
check(car.shiftStrength > 0 && abs(car.heave) > 0, "Explicit demo gear change excites a damped suspension pulse")
let staleWheel = car.wheelAngle, staleWind = car.windPhase
car.receive(carInput(51, 10.2, gear: 3, demo: true), now: 11.3)
car.advance(dt: 0.1, now: 11.3)
check(car.wheelAngle == staleWheel && car.windPhase == staleWind && car.windOpacity == 0 && car.heave == 0 && car.pitch == 0,
      "Repeated UI frames cannot keep stale wheels, airflow or suspension moving")
var liveCar = RetroCarMotion()
liveCar.receive(carInput(40, 20, gear: 1), now: 20)
liveCar.receive(carInput(42, 20.2, gear: 2), now: 20.2)
liveCar.advance(dt: 0.1, now: 20.3)
check(liveCar.shiftStrength == 0 && liveCar.pitch > 0, "Real mode ignores synthetic gears but shows acceleration pitch")
liveCar.receive(carInput(30, 20.4, gear: 3), now: 20.4)
for i in 1...5 { liveCar.advance(dt: 0.1, now: 20.4 + Double(i) / 10) }
check(liveCar.pitch < 0, "Deceleration brings the left-facing nose down")
let beforeReduce = liveCar.wheelAngle
liveCar.advance(dt: 0.1, now: 20.95, reducedMotion: true)
check(liveCar.wheelAngle == beforeReduce && liveCar.heave == 0 && liveCar.pitch == 0 && liveCar.windOpacity == 0,
      "Reduce Motion freezes wheels and suppresses suspension and air")
liveCar.receive(carInput(0, 21), now: 21)
liveCar.advance(dt: 0.1, now: 21.1)
check(liveCar.speed == 0 && liveCar.heave == 0 && liveCar.pitch == 0 && liveCar.windOpacity == 0, "Actual zero immediately settles the car")
var gapCar = RetroCarMotion()
gapCar.receive(carInput(10, 30, gear: 1, demo: true), now: 30)
gapCar.receive(carInput(100, 33, gear: 6, demo: true), now: 33)
gapCar.advance(dt: 0.1, now: 33.1)
check(gapCar.shiftStrength == 0 && gapCar.pitch == 0, "Sample gap cannot imply a shift or acceleration")
let beforeCarGap = gapCar.wheelAngle
gapCar.advance(dt: 3, now: 33.2)
check(gapCar.wheelAngle == beforeCarGap && gapCar.heave == 0, "Large render gap never integrates a wheel backlog")
for bad in [Double.nan, .infinity, -1, 301] {
    gapCar.receive(carInput(bad, 34), now: 34)
    gapCar.advance(dt: 0.1, now: 34.1)
    check(gapCar.speed == 0 && gapCar.windOpacity == 0 && gapCar.wheelAngle.isFinite, "Invalid speed leaves finite, stationary car effects")
}
var car30 = RetroCarMotion(), car60 = RetroCarMotion()
car30.receive(carInput(80, 0), now: 0); car60.receive(carInput(80, 0), now: 0)
for i in 1...24 { car30.advance(dt: 1.0/30, now: Double(i)/30) }
for i in 1...48 { car60.advance(dt: 1.0/60, now: Double(i)/60) }
check(abs(car30.wheelAngle - car60.wheelAngle) < 0.00001 && abs(car30.heave - car60.heave) < 0.00001,
      "Fixed suspension substeps preserve motion across 30 and 60 Hz rendering")
var car120 = RetroCarMotion()
car120.receive(carInput(80, 0), now: 0)
for i in 1...96 { car120.advance(dt: 1.0/120, now: Double(i)/120) }
check(abs(car60.wheelAngle - car120.wheelAngle) < 0.00001 && abs(car60.heave - car120.heave) < 0.00001,
      "High refresh rendering preserves the same wheel and suspension timing")
var longCar = RetroCarMotion()
var carBounds = true
for frame in 0..<44400 {
    let time = Double(frame) / 60
    if frame.isMultiple(of: 6) {
        let drive = DemoTelemetry.driveState(elapsed: time, fixedSpeed: nil)
        longCar.receive(carInput(drive.speed, time, gear: drive.gear, demo: true), now: time)
    }
    longCar.advance(dt: 1.0/60, now: time)
    carBounds = carBounds && longCar.wheelAngle.isFinite && (0..<(2 * .pi)).contains(longCar.wheelAngle)
        && (0..<900).contains(longCar.windPhase) && abs(longCar.heave) <= 10 && abs(longCar.pitch) <= 0.75
        && (0...0.13).contains(longCar.windOpacity)
}
check(carBounds, "Ten demo cycles keep all car phases, suspension and opacity bounded")
longCar.receive(carInput(nil, 741), now: 741)
check(longCar.speed == 0 && longCar.windOpacity == 0 && longCar.shiftStrength == 0, "End simulation clears every car motion source")

// HighRev is only a gated visual state machine, with raw-reading expiry and hysteresis.
func highRevSample(_ rpm: Double?, _ time: Double, demo: Bool = true) -> RetroReadoutSample {
    RetroReadoutSample(value: rpm, time: time, maximumAge: 1, isDemo: demo)
}
var highRev = RetroHighRevMode()
highRev.update(sample: highRevSample(4999, 0), now: 0, enabled: true, threshold: 5000)
check(highRev.phase == .normal, "HighRev visual stays off below its configured threshold")
highRev.update(sample: highRevSample(5100, 0.1), now: 0.1, enabled: true, threshold: 5000)
highRev.update(sample: highRevSample(4900, 0.2), now: 0.2, enabled: true, threshold: 5000)
check(highRev.phase == .normal, "One brief RPM spike cannot start the visual sequence")
for i in 3...8 {
    let t = Double(i)/10
    highRev.update(sample: highRevSample(5100, t), now: t, enabled: true, threshold: 5000)
}
check(highRev.phase == .flashing, "Sustained threshold crossing starts HighRev text pulses")
let flashStart = highRev.flashStarted!
check(abs(highRev.textOpacity(at: flashStart, reducedMotion: false) - 1) < 0.00001 &&
      abs(highRev.textOpacity(at: flashStart + 0.5, reducedMotion: false) - 0.12) < 0.00001,
      "HighRev pulses gently once per second without full-screen flashing")
check(highRev.textOpacity(at: flashStart + 0.5, reducedMotion: true) == 1, "Reduce Motion turns flashing into a steady announcement")
for i in 9...39 {
    let t = Double(i)/10
    highRev.update(sample: highRevSample(5300, t), now: t, enabled: true, threshold: 5000)
}
check(highRev.phase == .active && highRev.flashStarted == nil, "Three seconds of announcement transition into sustained visual mode")
for i in 40...45 {
    let t = Double(i)/10
    highRev.update(sample: highRevSample(4400, t), now: t, enabled: true, threshold: 5000)
}
check(highRev.phase == .active, "A short shift RPM dip does not restart the sequence")
highRev.update(sample: highRevSample(4900, 4.6), now: 4.6, enabled: true, threshold: 5000)
check(highRev.phase == .active, "Hysteresis holds the visual state between entry and exit thresholds")
for i in 47...64 {
    let t = Double(i)/10
    highRev.update(sample: highRevSample(4300, t), now: t, enabled: true, threshold: 5000)
}
check(highRev.phase == .normal, "Sustained low RPM exits the mode and permits a later crossing")
for i in 65...70 {
    let t = Double(i)/10
    highRev.update(sample: highRevSample(5300, t), now: t, enabled: true, threshold: 5000)
}
check(highRev.phase == .flashing, "A new sustained crossing can re-arm the visual sequence")
highRev.update(sample: highRevSample(nil, 7.1), now: 7.1, enabled: true, threshold: 5000)
check(highRev.phase == .normal, "Ending demo or losing RPM immediately removes HighRev visuals")
for i in 80...85 {
    let t = Double(i)/10
    highRev.update(sample: highRevSample(5300, t), now: t, enabled: true, threshold: 5000)
}
highRev.update(sample: highRevSample(5300, 8.5), now: 9.6, enabled: true, threshold: 5000)
check(highRev.phase == .normal, "Repeated rendering cannot preserve the mode with stale RPM")
for i in 100...105 {
    let t = Double(i)/10
    highRev.update(sample: highRevSample(5300, t), now: t, enabled: true, threshold: 5000)
}
highRev.update(sample: highRevSample(5300, 10.6, demo: false), now: 10.6, enabled: true, threshold: 5000)
check(highRev.phase == .normal, "Switching from demo to live data clears the visual latch")
highRev.update(sample: highRevSample(5300, 10.7, demo: false), now: 10.7, enabled: false, threshold: 5000)
check(highRev.phase == .normal, "Settings toggle disables all HighRev effects immediately")
check(RetroHighRevMode.threshold(1) == 5000 && RetroHighRevMode.threshold(6000) == 6000, "Invalid saved threshold restores the default")
var changedHighRev = RetroHighRevMode()
for i in 0...6 {
    let t = Double(i)/10
    changedHighRev.update(sample: highRevSample(5300, t), now: t, enabled: true, threshold: 5000)
}
changedHighRev.update(sample: highRevSample(5300, 0.7), now: 0.7, enabled: true, threshold: 6000)
check(changedHighRev.phase == .normal, "Changing threshold resets the sequence against the new boundary")
for bad in [Double.nan, Double.infinity, -1, 17000] {
    changedHighRev.update(sample: highRevSample(bad, 1), now: 1, enabled: true, threshold: 4000)
    check(changedHighRev.phase == .normal, "Invalid RPM never engages the HighRev visual")
}
var demoHighRev = RetroHighRevMode(), activeFrames = 0
for frame in 0..<740 {
    let t = Double(frame)/10
    let drive = DemoTelemetry.driveState(elapsed: t, fixedSpeed: nil)
    demoHighRev.update(sample: highRevSample(drive.rpm, t), now: t, enabled: true, threshold: 5000)
    if demoHighRev.phase == .active { activeFrames += 1 }
}
check(activeFrames > 0 && demoHighRev.phase == .normal, "Normal demo reaches HighRev visuals and returns to normal by the end of its cycle")

print("PASS: \(checks) checks including fifteen catalog parameters, derived pressure validity, multi-protocol routing and bounded sampling")
