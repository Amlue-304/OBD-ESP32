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
