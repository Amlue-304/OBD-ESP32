import Foundation

enum OBDCommand: String, CaseIterable {
    case identify = "ATI"
    case defaults = "ATD"
    case protocolNumber = "ATDPN"
    case echoOff = "ATE0"
    case linefeedsOff = "ATL0"
    case spacesOn = "ATS1"
    case headersOn = "ATH1"
    case automaticProtocol = "ATSP0"
    case supported = "0100"
    case supported20 = "0120"
    case supported40 = "0140"
    case speed = "010D"
    case rpm = "010C"
    case coolant = "0105"
    case oil = "015C"
    case voltage = "0142"
    case intakeTemperature = "010F"
    case manifoldPressure = "010B"
    case barometricPressure = "0133"
    case fuelLevel = "012F"
    case ambientTemperature = "0146"
    case engineLoad = "0104"
    case massAirFlow = "0110"
    case throttlePosition = "0111"
    case acceleratorPosition = "0149"
    case ignitionAdvance = "010E"
    case confirmedFaultCodes = "03"
    case pendingFaultCodes = "07"
    case permanentFaultCodes = "0A"

    static let initialization: [OBDCommand] = [
        .identify, .defaults, .echoOff, .linefeedsOff, .spacesOn,
        .headersOn, .automaticProtocol, .supported, .protocolNumber
    ]

    var bytes: Data { Data((rawValue + "\r").utf8) }
    var metric: VehicleMetric? { VehicleMetric.allCases.first { $0.command == self } }
    var supportBase: UInt8? {
        switch self {
        case .supported: return 0
        case .supported20: return 0x20
        case .supported40: return 0x40
        default: return nil
        }
    }
}

enum OBDProtocolError: Error {
    case oversizedResponse
    case unexpectedTrailingData
}

/// Reassembles BLE notifications. One command, one prompt-terminated reply.
struct OBDResponseBuffer {
    static let maximumBytes = 65_536
    private var bytes = Data()
    var bufferedByteCount: Int { bytes.count }

    mutating func append(_ data: Data) throws -> String? {
        guard data.count <= Self.maximumBytes - bytes.count else { throw OBDProtocolError.oversizedResponse }
        bytes.append(data)
        guard let prompt = bytes.firstIndex(of: 0x3E) else { return nil }
        let remainder = bytes[bytes.index(after: prompt)...]
        guard remainder.allSatisfy({ [0x0D, 0x0A, 0x20].contains($0) }) else {
            throw OBDProtocolError.unexpectedTrailingData
        }
        let response = String(decoding: bytes[...prompt], as: UTF8.self)
        bytes.removeAll(keepingCapacity: true)
        return response
    }
}

enum OBDProtocol {
    /// Legacy convenience for recorded vehicle fixtures; live sessions use the router.
    static func payload(in response: String, pid: UInt8, count: Int,
                        source: String = "7E8") -> [UInt8]? {
        let replies = DiagnosticFrameDecoder.frames(in: response, protocol: .can11_500)
            .filter { $0.source == source && $0.payload.count == count + 2 &&
                      $0.payload.first == 0x41 && $0.payload[1] == pid }
        let payloads = Set(replies.map(\.payload))
        guard payloads.count == 1, let payload = payloads.first else { return nil }
        return Array(payload.dropFirst(2))
    }

    static func speed(in response: String) -> Int? {
        payload(in: response, pid: 0x0D, count: 1).map { Int($0[0]) }
    }

    static func supportsSpeed(_ response: String) -> Bool {
        supportedPIDs(in: response, base: 0)?.contains(0x0D) == true
    }

    static func supportedPIDs(in response: String, base: UInt8) -> Set<UInt8>? {
        guard let data = payload(in: response, pid: base, count: 4) else { return nil }
        return supportedPIDs(payload: [0x41, base] + data, base: base)
    }

    static func supportedPIDs(payload: [UInt8], base: UInt8) -> Set<UInt8>? {
        guard payload.count == 6, payload[0] == 0x41, payload[1] == base, base <= 0xE0 else { return nil }
        let mask = payload.dropFirst(2).reduce(UInt32(0)) { ($0 << 8) | UInt32($1) }
        return Set((1...32).compactMap { offset in
            let pid = UInt16(base) + UInt16(offset)
            guard pid <= 255, mask & (UInt32(1) << (32 - offset)) != 0 else { return nil }
            return UInt8(pid)
        })
    }

    static func value(for metric: VehicleMetric, in response: String) -> Double? {
        guard let bytes = payload(in: response, pid: metric.pid, count: metric.byteCount) else { return nil }
        return value(for: metric, payload: [0x41, metric.pid] + bytes)
    }

    static func value(for metric: VehicleMetric, payload: [UInt8]) -> Double? {
        guard payload.count == metric.byteCount + 2, payload[0] == 0x41, payload[1] == metric.pid else { return nil }
        let bytes = Array(payload.dropFirst(2))
        let a = Double(bytes[0])
        switch metric {
        case .rpm: return (a * 256 + Double(bytes[1])) / 4
        case .voltage: return (a * 256 + Double(bytes[1])) / 1000
        case .massAirFlow: return (a * 256 + Double(bytes[1])) / 100
        case .ignitionAdvance: return a / 2 - 64
        case .coolant, .oil, .intakeTemperature, .ambientTemperature: return a - 40
        case .fuelLevel, .engineLoad, .throttlePosition, .acceleratorPosition: return a * 100 / 255
        default: return a
        }
    }
}

struct ResponseRate {
    static let maximumSamples = 128
    private var times: [TimeInterval] = []
    var sampleCount: Int { times.count }

    mutating func record(at time: TimeInterval) -> Double {
        times.append(time)
        times.removeAll { $0 < time - 10 }
        if times.count > Self.maximumSamples { times.removeFirst(times.count - Self.maximumSamples) }
        guard let first = times.first, times.count > 1, time - first >= 1 else { return 0 }
        return Double(times.count - 1) / (time - first)
    }
}
