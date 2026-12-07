import Foundation

func check(_ condition: @autoclosure () -> Bool, _ name: String) {
    precondition(condition(), name)
}

let fullRaw = 180 * 100.0 / 255
let beforeRaw = 50 * 100.0 / 255
let sample = FuelRoundSample.decode(Data([82, 10, 1, 1, 180, 3, 0]), at: Date(timeIntervalSince1970: 100))
check(sample?.percent == fullRaw && sample?.date == Date(timeIntervalSince1970: 97), "Round raw sample and age")
check(FuelRoundSample.decode(Data([82, 10, 1, 0, 0, 0, 0]), at: Date()) == nil, "Missing round sample")
check(FuelRoundSample.decode(Data([82, 10, 1, 1, 180, 45, 1]), at: Date()) == nil, "Expired round sample")
var garage = FuelGarage()
check(garage.active?.displayedPercent(for: fullRaw) == fullRaw, "First vehicle defaults to standard OBD")
garage.addVehicle("Another car", tankLiters: 50)
check(garage.active?.calibrationEnabled == false, "New vehicle defaults to standard OBD")
check(garage.active?.displayedPercent(for: fullRaw) == fullRaw, "New car keeps raw value")
check(garage.roundDisplayPacket == Data([82, 9, 1, 0, 0]), "New car disables round calibration")

let now = Date()
garage.updateActive { vehicle in
    vehicle.calibrationEnabled = true
    vehicle.rememberBefore(beforeRaw, at: now)
    check(vehicle.recordFull(liters: 30, odometerKm: 1000, rawPercent: fullRaw,
                             at: now.addingTimeInterval(600)), "First full record")
}
check(garage.active?.displayedPercent(for: beforeRaw) == 40,
      "Refill volume corrects the pre-fill anchor")
check(garage.active?.consumptionLitersPer100Km == nil, "One full cannot establish consumption")
check(garage.roundDisplayPacket == Data([82, 9, 1, 1, 2, 50, 40, 180, 100]),
      "Compact ordered anchor packet")
if let path = ProcessInfo.processInfo.environment["FUEL_TEST_PACKET_PATH"] {
    try garage.roundDisplayPacket.write(to: URL(fileURLWithPath: path))
}
garage.updateActive { vehicle in
    vehicle.rememberBefore(80 * 100.0 / 255, at: now.addingTimeInterval(1000))
    check(vehicle.recordFull(liters: 25, odometerKm: 1500, rawPercent: fullRaw,
                             at: now.addingTimeInterval(1200)), "Second full record")
}
check(abs((garage.active?.consumptionLitersPer100Km ?? 0) - 5) < 0.001,
      "Full-to-full consumption uses second fill and distance")
check(garage.active?.calibrationAnchors.count == 3, "Two refills produce three anchors")
garage.updateActive { vehicle in
    vehicle.rememberBefore(beforeRaw, at: now.addingTimeInterval(-7200))
    check(vehicle.recordFull(liters: 10, odometerKm: 1600, rawPercent: fullRaw,
                             at: now.addingTimeInterval(2000)), "Stale pre-fill sample does not block a record")
}
check(garage.active?.fills.last?.sensorBefore == nil, "Stale pre-fill sample is ignored")
let suiteName = "fuel-test-\(UUID().uuidString)"
let defaults = UserDefaults(suiteName: suiteName)!
garage.save(to: defaults)
let restored = FuelGarage.load(from: defaults)
check(restored.selectedID == garage.selectedID && restored.active?.fills.count == 3,
      "Selected vehicle and fill history survive app restart")
let importURL = FileManager.default.temporaryDirectory.appendingPathComponent("fuel-import-\(UUID().uuidString).json")
try Data(#"{"name":"Example car","tankLiters":50,"fullSensorPercent":70.58823529411765,"litersAdded":30,"odometerKm":1000}"#.utf8)
    .write(to: importURL)
let imported = FuelGarage.load(from: UserDefaults(suiteName: "fuel-import-\(UUID().uuidString)")!, importURL: importURL)
check(imported.active?.name == "Example car" && imported.active?.fills.count == 1 &&
      imported.active?.displayedPercent(for: 180 * 100.0 / 255) == 100,
      "Private one-time import configures the existing vehicle")
check(!FileManager.default.fileExists(atPath: importURL.path), "One-time import file is removed")
defaults.removePersistentDomain(forName: suiteName)
print("Fuel profile, refill, consumption and wire checks passed")
