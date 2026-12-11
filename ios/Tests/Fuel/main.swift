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

// Automatic run log from the display (fuel_tracker.h wire format).
func runPacket(seq: UInt32, next: UInt32, stored: UInt8 = 1, local: UInt32 = 0, meters: UInt32, ml: UInt32 = 0,
               runS: UInt32 = 600, modelS: UInt32 = 600, start: UInt8, end: UInt8, minL: UInt8? = nil,
               maxL: UInt8? = nil, prior: UInt8 = 0, flags: UInt8) -> Data {
    func le(_ v: UInt32) -> [UInt8] { (0..<4).map { UInt8(truncatingIfNeeded: v >> ($0 * 8)) } }
    var b: [UInt8] = [82, 11, 1, 1] + le(next) + [stored, 0]
    b += le(seq) + le(local) + le(meters) + le(ml) + le(runS) + le(modelS)
    b += [start, end, minL ?? min(start, end), maxL ?? max(start, end), prior, flags]
    return Data(b)
}
let steady = FuelRunRecord.hasStart | FuelRunRecord.hasEnd | FuelRunRecord.hasPrior
check(FuelLogWire.request(from: 0x01020304) == Data([82, 11, 1, 4, 3, 2, 1]), "Run request is little-endian")
let utc = TimeZone(secondsFromGMT: 8 * 3600)!
let first = FuelLogWire.decode(runPacket(seq: 1, next: 2, local: 1_700_000_000 + 8 * 3600, meters: 12_345,
                                         ml: 900, start: 200, end: 190, flags: steady), zone: utc)
check(first?.record?.seq == 1 && first?.record?.distanceMeters == 12_345 && first?.record?.levelEnd == 190,
      "Run record fields decode")
check(first?.record?.startDate == Date(timeIntervalSince1970: 1_700_000_000), "Local start time maps back to UTC")
check(FuelLogWire.decode(Data([82, 11, 1, 0, 5, 0, 0, 0, 3, 1] + [UInt8](repeating: 0, count: 30)))
      == FuelLogPage(nextSeq: 5, stored: 3, runOpen: true, record: nil), "Caught-up page")
check(FuelLogWire.decode(Data([82, 11, 1, 1])) == nil, "Short run packet is rejected")
check(FuelLogWire.decode(runPacket(seq: 9, next: 9, meters: 1, start: 1, end: 1, flags: 0)) == nil,
      "Record numbered at or past next_seq is rejected")

var auto = FuelGarage()
check(auto.active?.autoConsumption == nil && auto.active?.trackedKm == 0, "No runs, no automatic figures")
// Ten 20 km runs, each dropping 5 raw steps (≈ 2 %): 0.98 L per run on a 50 L tank.
var level: UInt8 = 200
var more = true
for seq in UInt32(1)...10 {
    let page = FuelLogWire.decode(runPacket(seq: seq, next: 11, meters: 20_000, ml: 700, start: level,
                                            end: level - 5, prior: level, flags: steady))!
    more = auto.ingest(page)
    level -= 5
}
check(!more && auto.displayRunCursor == 11, "Cursor follows ingested runs")
check(auto.active?.autoConsumption == nil, "Consumption waits for the tank capacity")
auto.updateActive { $0.tankLiters = 50 }
let rate = auto.active?.autoConsumption
check(abs((rate?.litersPer100Km ?? 0) - 50 * 5 / 255 * 100 / 20) < 0.001 && rate?.km == 180,
      "Level-drop consumption chains consecutive runs")
check(abs((rate?.modelScale ?? 0) - 50.0 * 5 / 255 / 0.7) < 0.001, "Model scale relates level and model litres")
check(abs((auto.active?.trackedKm ?? 0) - 200) < 0.001, "Tracked distance sums runs")
let range = auto.active?.autoRangeKm(rawPercent: 50)
check(abs((range ?? 0) - 25 / (rate!.litersPer100Km) * 100) < 0.001, "Range from remaining litres")

// Refuel while parked: prior 150 → start 240.
_ = auto.ingest(FuelLogWire.decode(runPacket(seq: 11, next: 12, meters: 20_000, start: 240, end: 235,
                                             prior: 150, flags: steady | FuelRunRecord.refuel))!)
let refuel = auto.active?.autoRefuels.last
check(refuel?.id == 11 && abs((refuel?.liters ?? 0) - 50.0 * 90 / 255) < 0.001, "Parked refuel litres")
check(auto.active?.autoConsumption?.km == 180, "Refuel run is left out of consumption")
// Fuel added with the engine running.
_ = auto.ingest(FuelLogWire.decode(runPacket(seq: 12, next: 13, meters: 5_000, start: 100, end: 180, minL: 90,
                                             maxL: 185, prior: 235, flags: steady | FuelRunRecord.rise))!)
check(auto.active?.autoRefuels.last.map { abs(($0.liters ?? 0) - 50.0 * 95 / 255) < 0.001 } == true,
      "Running refuel uses the low and high levels")
// Duplicates and stale pages change nothing.
_ = auto.ingest(FuelLogWire.decode(runPacket(seq: 5, next: 13, meters: 1, start: 1, end: 1, flags: steady))!)
check(auto.active?.runs?.count == 12 && auto.displayRunCursor == 13, "Older run number is ignored")
// Display log restarted (reflashed): cursor goes back to 1.
check(auto.ingest(FuelLogPage(nextSeq: 3, stored: 2, runOpen: false, record: nil)) && auto.displayRunCursor == 1,
      "Restarted display log is fetched from its start")
_ = auto.ingest(FuelLogWire.decode(runPacket(seq: 1, next: 3, stored: 2, meters: 20_000, start: 180, end: 175,
                                             prior: 180, flags: steady))!)
check(auto.active?.runs?.count == 13 && auto.displayRunCursor == 2, "Runs after a restart are kept")
// Profiles saved before the run log still load.
let legacy = try JSONDecoder().decode(FuelGarage.self, from: JSONEncoder().encode(FuelGarage()))
check(legacy.displayRunCursor == nil && legacy.active?.runs == nil, "Old saved garage decodes")
var stored = try JSONSerialization.jsonObject(with: JSONEncoder().encode(auto)) as! [String: Any]
stored.removeValue(forKey: "displayRunCursor")
check((try? JSONDecoder().decode(FuelGarage.self, from: JSONSerialization.data(withJSONObject: stored))) != nil,
      "Garage without the cursor key decodes")
print("Fuel profile, refill, consumption, run log and wire checks passed")
