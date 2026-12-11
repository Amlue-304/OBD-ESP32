import Foundation

func check(_ condition: @autoclosure () -> Bool, _ description: String) {
    precondition(condition(), description)
}

func source(_ id: String, in scan: FaultCodeScan, kind: FaultCodeKind) -> FaultCodeSource.Result? {
    scan.results[kind]?.first { $0.id == id }?.result
}

// Selected command/reply pairs from the R36 capture on 2026-12-05.
var r36 = [
    "ATDPN": "A6\r\r>",
    "0100": "SEARCHING...\r7E8 06 41 00 BF 9F A8 93\r7E9 06 41 00 98 18 80 01\r\r>",
    "03": "7E8 04 43 01 06 91\r7E9 02 43 00\r\r>",
    "07": "7E8 04 47 01 06 91\r7E9 02 47 00\r\r>",
    "0A": "7E9 02 4A 00\r\r>",
]
if let path = ProcessInfo.processInfo.environment["R36_REPLAY_PATH"] {
    struct CaptureRow: Decodable { var command: String?; var raw: String?; var event: String? }
    let capture = try String(contentsOfFile: path, encoding: .utf8)
    let rows = try capture.split(separator: "\n").map { try JSONDecoder().decode(CaptureRow.self, from: Data($0.utf8)) }
    check(rows.last?.event == "complete", "R36 capture completed")
    let commands = Set(r36.keys)
    r36.removeAll()
    for row in rows {
        if let command = row.command, commands.contains(command), let raw = row.raw {
            r36[command] = raw
        }
    }
    check(Set(r36.keys) == commands, "Complete R36 diagnostic replay")
}

let wireProtocol = VehicleProtocol.detected(in: r36["ATDPN"]!)!
check(wireProtocol == .can11_500, "R36 protocol")
var handler = GenericOBDHandler(wireProtocol: wireProtocol)
check(handler.discover(r36["0100"]!, base: 0), "R36 ECU discovery")
var scan = FaultCodeScan(handler: handler)
scan.accept(r36["07"]!, for: .pending)
check(scan.next == .confirmed && scan.results.isEmpty, "Out-of-order reply must not advance the scan")
for kind in FaultCodeKind.allCases {
    check(scan.next == kind, "Read the requested mode in order")
    check(kind.command.rawValue == String(format: "%02X", kind.rawValue), "Use the standard read service")
    check(ReadOnlyRequestPolicy.allows(command: kind.command, bytes: kind.command.bytes), "Allow fixed fault read")
    check(!ReadOnlyRequestPolicy.allows(command: kind.command, bytes: Data("04\r".utf8)), "Reject code clearing")
    check(!ReadOnlyRequestPolicy.allows(command: kind.command, bytes: Data("14FFFFFF\r".utf8)), "Reject UDS clearing")
    let raw = Data(r36[kind.command.rawValue]!.utf8)
    let midpoint = raw.count / 2
    var buffer = OBDResponseBuffer()
    let partial = try buffer.append(Data(raw.prefix(midpoint)))
    check(partial == nil, "The scan must wait for the adapter prompt")
    let assembled = try buffer.append(Data(raw.dropFirst(midpoint)))
    scan.accept(assembled!, for: kind)
}
let fanCode = FaultCode(first: 0x06, second: 0x91)
check(fanCode.value == "P0691" && fanCode.explanation == "1 号冷却风扇控制电路信号过低", "R36 display row")
for kind in [FaultCodeKind.confirmed, .pending] {
    check(source("7E8", in: scan, kind: kind) == .codes([fanCode]), "R36 7E8 returns P0691 in \(kind)")
    check(source("7E9", in: scan, kind: kind) == .codes([]), "R36 7E9 confirmed zero in \(kind)")
}
check(scan.next == nil, "All three requests completed")
check(source("7E8", in: scan, kind: .permanent) == .noReply, "Missing R36 permanent reply is unknown")
check(source("7E9", in: scan, kind: .permanent) == .codes([]), "R36 7E9 returns zero permanent codes")

var otherCAN = FaultCodeScan(handler: handler)
otherCAN.accept("7E8 10 0A 43 04 06 91 01 23\r7E9 02 43 00\r7E8 21 52 34 C1 23 00 00 00\r>", for: .confirmed)
let multiple = [FaultCode(first: 0x52, second: 0x34), FaultCode(first: 0x01, second: 0x23),
                fanCode, FaultCode(first: 0xC1, second: 0x23)]
check(source("7E8", in: otherCAN, kind: .confirmed) == .codes(multiple), "Assemble interleaved CAN replies by ECU")
check(source("7E9", in: otherCAN, kind: .confirmed) == .codes([]), "Interleaved single frame remains separate")
otherCAN.accept("7E8 10 0A 47 04 06 91 01 23\r7E8 22 52 34 C1 23\r7E9 04 47 02 06 91\r>", for: .pending)
check(source("7E8", in: otherCAN, kind: .pending) == .noReply, "Wrong CAN sequence cannot produce partial codes")
check(source("7E9", in: otherCAN, kind: .pending) == .invalidReply, "Count must match payload")
otherCAN.accept("7E8 03 7F 0A 11\r7E9 04 4A 01 00 00\r>", for: .permanent)
check(source("7E8", in: otherCAN, kind: .permanent) == .rejected(0x11), "A negative reply remains distinguishable")
check(source("7E9", in: otherCAN, kind: .permanent) == .invalidReply, "CAN count cannot include an empty code")

var extended = FaultCodeScan(handler: GenericOBDHandler(wireProtocol: .can29_500))
extended.accept("18 DA F1 11 8 04 43 01 06 91 00 00 00\r123 04 43 01 06 91\r>", for: .confirmed)
check(extended.results[.confirmed] == [FaultCodeSource(id: "18DAF111", result: .codes([fanCode]))],
      "Accept a padded extended diagnostic frame with DLC and ignore other addresses")

func legacyFrame(_ bytes: [UInt8]) -> String {
    let checksum = bytes.reduce(UInt8(0)) { $0 &+ $1 }
    return (bytes + [checksum]).map { String(format: "%02X", $0) }.joined(separator: " ") + "\r>"
}
var legacy = FaultCodeScan(handler: GenericOBDHandler(wireProtocol: .iso9141))
legacy.accept(legacyFrame([0x48, 0x6B, 0x12, 0x43, 0x06, 0x91, 0x00, 0x00, 0x00, 0x00]), for: .confirmed)
check(source("K:12", in: legacy, kind: .confirmed) == .codes([fanCode]), "ISO 9141 reply has no count byte")
var kwp = FaultCodeScan(handler: GenericOBDHandler(wireProtocol: .kwpFast))
kwp.accept(legacyFrame([0x83, 0xF1, 0x12, 0x43, 0x00, 0x00]), for: .confirmed)
check(source("K:12", in: kwp, kind: .confirmed) == .codes([]), "An all-zero KWP reply is a valid empty list")
print("Fault code checks passed: R36 P0691, no-reply vs zero, ISO-TP, legacy and read-only policy.")
