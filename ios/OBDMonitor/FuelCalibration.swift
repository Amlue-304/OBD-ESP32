import Foundation

struct FuelSensorSnapshot: Codable, Equatable {
    let percent: Double
    let date: Date
}

enum FuelRoundSample {
    static func decode(_ data: Data, at now: Date) -> FuelSensorSnapshot? {
        guard data.count == 7, data[0] == 82, data[1] == 10,
              data[2] == 1, data[3] == 1 else { return nil }
        let age = Int(data[5]) | Int(data[6]) << 8
        guard age <= 300 else { return nil }
        return FuelSensorSnapshot(percent: Double(data[4]) * 100 / 255,
                                  date: now.addingTimeInterval(-Double(age)))
    }
}

struct FuelFillRecord: Codable, Identifiable, Equatable {
    let id: UUID
    let date: Date
    let odometerKm: Double
    let litersAdded: Double
    let sensorBefore: Double?
    let sensorFull: Double?
}

/// A vehicle starts with its standard OBD value. Calibration is an explicit choice.
struct FuelVehicleProfile: Codable, Identifiable, Equatable {
    var id = UUID()
    var name: String
    var tankLiters: Double?
    var calibrationEnabled = false
    var fullSensorPercent: Double?
    var pendingBefore: FuelSensorSnapshot?
    var fills: [FuelFillRecord] = []
    /// Engine runs logged by the round display, oldest first. Optional so
    /// profiles saved before the automatic log still decode.
    var runs: [FuelRunRecord]?

    var calibrationAnchors: [(sensor: Double, fuel: Double)] {
        guard calibrationEnabled, let full = fullSensorPercent, full > 0 else { return [] }
        let fullByte = Int((full * 255 / 100).rounded())
        guard fullByte > 0 else { return [] }
        var candidates: [(sensor: Double, fuel: Double)] = []
        if let capacity = tankLiters, capacity > 0 {
            for fill in fills.reversed() {
                guard let before = fill.sensorBefore, let after = fill.sensorFull,
                      after > before + 1, abs(after - full) <= 2,
                      fill.litersAdded > 0, fill.litersAdded <= capacity,
                      candidates.count < 3 else { continue }
                let remaining = 100 * (1 - fill.litersAdded / capacity)
                let beforeByte = Int((before * 255 / 100).rounded())
                let remainingPercent = Int(remaining.rounded())
                guard beforeByte > 0, beforeByte < fullByte,
                      remainingPercent > 0, remainingPercent < 100,
                      !candidates.contains(where: { abs($0.sensor - before) < 100 / 255 }) else { continue }
                candidates.append((Double(beforeByte) * 100 / 255, Double(remainingPercent)))
            }
        }
        var anchors: [(sensor: Double, fuel: Double)] = []
        for candidate in candidates.sorted(by: { $0.sensor < $1.sensor }) {
            if candidate.fuel > (anchors.last?.fuel ?? 0) { anchors.append(candidate) }
        }
        anchors.append((Double(fullByte) * 100 / 255, 100))
        return anchors
    }

    func displayedPercent(for rawPercent: Double) -> Double {
        guard rawPercent.isFinite else { return rawPercent }
        let anchors = calibrationAnchors
        guard !anchors.isEmpty else { return rawPercent }
        var previous = (sensor: 0.0, fuel: 0.0)
        for anchor in anchors {
            if rawPercent <= anchor.sensor {
                let fraction = (rawPercent - previous.sensor) / (anchor.sensor - previous.sensor)
                return min(100, max(0, previous.fuel + fraction * (anchor.fuel - previous.fuel)))
            }
            previous = anchor
        }
        return 100
    }

    var consumptionLitersPer100Km: Double? {
        guard fills.count >= 2 else { return nil }
        let recent = Array(fills.suffix(4))
        var liters = 0.0, km = 0.0
        for (previous, next) in zip(recent, recent.dropFirst()) {
            let distance = next.odometerKm - previous.odometerKm
            if distance > 0, distance < 3000, next.litersAdded > 0, next.litersAdded < 100 {
                liters += next.litersAdded; km += distance
            }
        }
        return km > 0 ? liters * 100 / km : nil
    }

    mutating func rememberBefore(_ rawPercent: Double, at date: Date) {
        guard rawPercent.isFinite, (0...100).contains(rawPercent) else { return }
        pendingBefore = FuelSensorSnapshot(percent: rawPercent, date: date)
    }

    mutating func recordFull(liters: Double, odometerKm: Double, rawPercent: Double?, at date: Date) -> Bool {
        guard liters.isFinite, liters > 0, liters < 150,
              odometerKm.isFinite, odometerKm >= 0,
              fills.last.map({ odometerKm > $0.odometerKm && date >= $0.date }) ?? true else { return false }
        let full = rawPercent.flatMap { $0.isFinite && (0...100).contains($0) ? $0 : nil }
        let before = pendingBefore.flatMap {
            date.timeIntervalSince($0.date) >= 0 && date.timeIntervalSince($0.date) <= 3600 ? $0.percent : nil
        }
        fills.append(FuelFillRecord(id: UUID(), date: date, odometerKm: odometerKm,
                                    litersAdded: liters, sensorBefore: before, sensorFull: full))
        if let full { fullSensorPercent = full }
        pendingBefore = nil
        return true
    }

    /// R9 v1: up to four ordered sensor-byte/display-percent anchors.
    var roundDisplayPacket: Data {
        let points = calibrationAnchors.map {
            (raw: UInt8(clamping: Int(($0.sensor * 255 / 100).rounded())),
             percent: UInt8(clamping: Int($0.fuel.rounded())))
        }
        guard !points.isEmpty else { return Data([82, 9, 1, 0, 0]) }
        var packet = Data([82, 9, 1, 1, UInt8(points.count)])
        for point in points { packet.append(point.raw); packet.append(point.percent) }
        return packet
    }
}

struct FuelGarage: Codable, Equatable {
    var profiles: [FuelVehicleProfile]
    var selectedID: UUID
    /// Next display run number to fetch (the display numbers runs from 1).
    var displayRunCursor: UInt32?

    /// Store one page read from the display. Returns true while more remain.
    @discardableResult mutating func ingest(_ page: FuelLogPage) -> Bool {
        let cursor = displayRunCursor ?? 1
        if page.nextSeq < cursor {
            // The display's log restarted (erased or replaced): fetch from its start.
            displayRunCursor = 1
            return page.stored > 0
        }
        guard let run = page.record else {
            displayRunCursor = page.nextSeq
            return false
        }
        guard run.seq >= cursor else { return false }
        updateActive { $0.ingest(run) }
        displayRunCursor = run.seq &+ 1
        return displayRunCursor! < page.nextSeq
    }

    init() {
        let vehicle = FuelVehicleProfile(name: "当前车辆", tankLiters: nil)
        profiles = [vehicle]
        selectedID = vehicle.id
    }

    var active: FuelVehicleProfile? { profiles.first { $0.id == selectedID } }
    var roundDisplayPacket: Data { active?.roundDisplayPacket ?? Data([82, 9, 1, 0, 0]) }

    mutating func addVehicle(_ name: String, tankLiters: Double?) {
        let trimmed = name.trimmingCharacters(in: .whitespacesAndNewlines)
        guard !trimmed.isEmpty else { return }
        let capacity = tankLiters.flatMap { $0.isFinite && $0 > 0 && $0 < 200 ? $0 : nil }
        let profile = FuelVehicleProfile(name: trimmed, tankLiters: capacity)
        profiles.append(profile)
        selectedID = profile.id
    }

    mutating func updateActive(_ body: (inout FuelVehicleProfile) -> Void) {
        guard let index = profiles.firstIndex(where: { $0.id == selectedID }) else { return }
        body(&profiles[index])
    }

    static let storageKey = "fuel.garage.v1"
    private struct ImportRecord: Decodable {
        let name: String
        let tankLiters: Double?
        let fullSensorPercent: Double
        let litersAdded: Double
        let odometerKm: Double
    }

    static var importURL: URL {
        FileManager.default.urls(for: .documentDirectory, in: .userDomainMask)[0]
            .appendingPathComponent("fuel-profile-import.json")
    }

    static func load(from defaults: UserDefaults = .standard, importURL: URL = importURL) -> FuelGarage {
        let stored = defaults.data(forKey: storageKey).flatMap { try? JSONDecoder().decode(FuelGarage.self, from: $0) }
        var garage = stored?.active == nil ? FuelGarage() : stored!
        guard let data = try? Data(contentsOf: importURL),
              let record = try? JSONDecoder().decode(ImportRecord.self, from: data),
              record.name.trimmingCharacters(in: .whitespacesAndNewlines).count > 0,
              record.tankLiters.map({ $0.isFinite && $0 > 0 && $0 < 200 }) ?? true,
              record.fullSensorPercent.isFinite, record.fullSensorPercent > 0, record.fullSensorPercent <= 100,
              record.litersAdded.isFinite, record.litersAdded > 0, record.litersAdded < 150,
              record.odometerKm.isFinite, record.odometerKm >= 0 else { return garage }
        let name = record.name.trimmingCharacters(in: .whitespacesAndNewlines)
        if let existing = garage.profiles.first(where: { $0.name == name }) {
            garage.selectedID = existing.id
        } else if garage.profiles.count == 1, garage.profiles[0].name == "当前车辆",
                  garage.profiles[0].fills.isEmpty {
            garage.profiles[0].name = name
        } else { garage.addVehicle(name, tankLiters: record.tankLiters) }
        garage.updateActive { vehicle in
            vehicle.tankLiters = record.tankLiters
            vehicle.calibrationEnabled = true
            vehicle.fullSensorPercent = record.fullSensorPercent
            if vehicle.fills.last.map({ record.odometerKm > $0.odometerKm }) ?? true {
                _ = vehicle.recordFull(liters: record.litersAdded, odometerKm: record.odometerKm,
                                       rawPercent: record.fullSensorPercent, at: Date())
            }
        }
        garage.save(to: defaults)
        try? FileManager.default.removeItem(at: importURL)
        return garage
    }

    func save(to defaults: UserDefaults = .standard) {
        if let data = try? JSONEncoder().encode(self) { defaults.set(data, forKey: Self.storageKey) }
    }
}

// MARK: Automatic run log (round display firmware, fuel_tracker.h)

struct FuelRunRecord: Codable, Equatable, Identifiable {
    static let hasStart: UInt8 = 1, hasEnd: UInt8 = 2, hasPrior: UInt8 = 4
    static let refuel: UInt8 = 8, rise: UInt8 = 16, recovered: UInt8 = 32

    let seq: UInt32
    let startDate: Date?
    let distanceMeters: UInt32
    /// Uncalibrated speed-density estimate from the display (nominal 2.0 L engine).
    let modelMilliliters: UInt32
    let runSeconds: UInt32
    let modelSeconds: UInt32
    /// Raw PID 2F bytes (0–255).
    let levelStart: UInt8, levelEnd: UInt8, levelMin: UInt8, levelMax: UInt8, priorLevel: UInt8
    let flags: UInt8

    var id: UInt32 { seq }
    func has(_ flag: UInt8) -> Bool { flags & flag != 0 }
    static func percent(_ raw: UInt8) -> Double { Double(raw) * 100 / 255 }

    /// Raw levels before and after fuel was added during or just before this run.
    var refuelLevels: (before: UInt8, after: UInt8)? {
        if has(Self.refuel), has(Self.hasPrior), has(Self.hasStart) { return (priorLevel, levelStart) }
        if has(Self.rise), has(Self.hasStart) { return (levelMin, levelMax) }
        return nil
    }
}

struct FuelLogPage: Equatable {
    let nextSeq: UInt32
    let stored: Int
    let runOpen: Bool
    let record: FuelRunRecord?
}

enum FuelLogWire {
    static let packetBytes = 40

    static func request(from seq: UInt32) -> Data {
        Data([82, 11, 1] + (0..<4).map { UInt8(truncatingIfNeeded: seq >> ($0 * 8)) })
    }

    /// The display stamps runs in local time; `zone` turns that back into a Date.
    static func decode(_ data: Data, zone: TimeZone = .current) -> FuelLogPage? {
        let b = [UInt8](data)
        guard b.count == packetBytes, b[0] == 82, b[1] == 11, b[2] == 1, b[3] <= 1 else { return nil }
        func u32(_ i: Int) -> UInt32 { (0..<4).reduce(UInt32(0)) { $0 | UInt32(b[i + $1]) << ($1 * 8) } }
        var record: FuelRunRecord?
        if b[3] == 1 {
            let local = u32(14)
            let date = local == 0 ? nil : {
                let approx = Date(timeIntervalSince1970: TimeInterval(local))
                return approx.addingTimeInterval(-TimeInterval(zone.secondsFromGMT(for: approx)))
            }()
            record = FuelRunRecord(seq: u32(10), startDate: date, distanceMeters: u32(18),
                                   modelMilliliters: u32(22), runSeconds: u32(26), modelSeconds: u32(30),
                                   levelStart: b[34], levelEnd: b[35], levelMin: b[36], levelMax: b[37],
                                   priorLevel: b[38], flags: b[39])
            guard record!.seq > 0, record!.seq < u32(4) else { return nil }
        }
        return FuelLogPage(nextSeq: u32(4), stored: Int(b[8]), runOpen: b[9] == 1, record: record)
    }
}

struct FuelAutoRefuel: Identifiable, Equatable {
    let id: UInt32
    let date: Date?
    let beforePercent: Double
    let afterPercent: Double
    /// Needs the tank capacity, the one value a user enters once.
    let liters: Double?
}

struct FuelAutoConsumption: Equatable {
    let litersPer100Km: Double
    let km: Double
    /// Level-based litres per model litre: the display model's scale for this car.
    let modelScale: Double?
}

extension FuelVehicleProfile {
    static let runHistoryLimit = 500

    mutating func ingest(_ run: FuelRunRecord) {
        var list = runs ?? []
        guard !list.contains(run) else { return }
        list.append(run)
        if list.count > Self.runHistoryLimit { list.removeFirst(list.count - Self.runHistoryLimit) }
        runs = list
    }

    var trackedKm: Double { Double((runs ?? []).reduce(UInt64(0)) { $0 + UInt64($1.distanceMeters) }) / 1000 }

    private func shownPercent(_ raw: UInt8) -> Double { displayedPercent(for: FuelRunRecord.percent(raw)) }

    var autoRefuels: [FuelAutoRefuel] {
        (runs ?? []).compactMap { run in
            guard let levels = run.refuelLevels else { return nil }
            let before = shownPercent(levels.before), after = shownPercent(levels.after)
            return FuelAutoRefuel(id: run.seq, date: run.startDate, beforePercent: before, afterPercent: after,
                                  liters: tankLiters.map { $0 * (after - before) / 100 })
        }
    }

    /// Fuel used from the level drop between consecutive runs' final steady
    /// readings, over the latest ~500 km. The whole run's distance counts,
    /// since the previous run ended at the level this one starts from.
    var autoConsumption: FuelAutoConsumption? {
        guard let tank = tankLiters, tank > 0, let list = runs, list.count >= 2 else { return nil }
        var liters = 0.0, km = 0.0, modelLiters = 0.0, modelLevelLiters = 0.0
        for (previous, run) in zip(list, list.dropFirst()).reversed() {
            guard run.seq == previous.seq &+ 1, previous.has(FuelRunRecord.hasEnd), run.has(FuelRunRecord.hasEnd),
                  run.refuelLevels == nil else { continue }
            let used = tank * (shownPercent(previous.levelEnd) - shownPercent(run.levelEnd)) / 100
            // A small top-up below the refuel threshold reads as negative use.
            guard used > -0.5 else { continue }
            liters += used
            km += Double(run.distanceMeters) / 1000
            if run.runSeconds > 0, Double(run.modelSeconds) >= 0.8 * Double(run.runSeconds) {
                modelLiters += Double(run.modelMilliliters) / 1000
                modelLevelLiters += used
            }
            if km >= 500 { break }
        }
        guard km >= 50, liters >= 2 else { return nil }
        return FuelAutoConsumption(litersPer100Km: liters * 100 / km, km: km,
                                   modelScale: modelLiters >= 2 ? modelLevelLiters / modelLiters : nil)
    }

    func autoRangeKm(rawPercent: Double) -> Double? {
        guard let tank = tankLiters, let rate = autoConsumption?.litersPer100Km, rate > 0, rawPercent.isFinite
        else { return nil }
        return tank * displayedPercent(for: rawPercent) / 100 / rate * 100
    }
}
