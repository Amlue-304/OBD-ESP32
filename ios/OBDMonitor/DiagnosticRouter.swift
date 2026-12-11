import Foundation

/// ATDPN is read only after 0100 has triggered the adapter's automatic search.
enum VehicleProtocol: String, CaseIterable {
    case iso9141 = "3", kwpSlow = "4", kwpFast = "5"
    case can11_500 = "6", can29_500 = "7", can11_250 = "8", can29_250 = "9"

    enum Family { case can11, can29, iso9141, kwp }
    var family: Family {
        switch self {
        case .can11_500, .can11_250: return .can11
        case .can29_500, .can29_250: return .can29
        case .iso9141: return .iso9141
        case .kwpSlow, .kwpFast: return .kwp
        }
    }
    var title: String {
        switch self {
        case .iso9141: return "ISO 9141-2"
        case .kwpSlow: return "ISO 14230-4 KWP（慢初始化）"
        case .kwpFast: return "ISO 14230-4 KWP（快初始化）"
        case .can11_500: return "CAN 11-bit / 500 kbit/s"
        case .can29_500: return "CAN 29-bit / 500 kbit/s"
        case .can11_250: return "CAN 11-bit / 250 kbit/s"
        case .can29_250: return "CAN 29-bit / 250 kbit/s"
        }
    }
    static func detected(in raw: String) -> VehicleProtocol? {
        let candidates = raw.uppercased().replacingOccurrences(of: ">", with: "")
            .components(separatedBy: .newlines).compactMap { line -> VehicleProtocol? in
                var value = line.trimmingCharacters(in: .whitespaces)
                if value.count == 2 && value.hasPrefix("A") { value.removeFirst() }
                return VehicleProtocol(rawValue: value)
            }
        return Set(candidates).count == 1 ? candidates.first : nil
    }
    /// Show only short protocol codes or known adapter errors, never arbitrary
    /// payloads that might belong to a previous command/session.
    static func reportSummary(in raw: String) -> String {
        let lines = raw.uppercased().replacingOccurrences(of: ">", with: "")
            .components(separatedBy: .newlines)
            .map { $0.trimmingCharacters(in: .whitespaces) }
            .filter { !$0.isEmpty && $0 != "ATDPN" }
        let known = Set(["?", "NO DATA", "UNABLE TO CONNECT", "ERROR", "BUS ERROR", "CAN ERROR", "STOPPED"])
        let safe = lines.prefix(4).map { line -> String in
            if line.count <= 2 && line.allSatisfy({ "0123456789ABCDEF".contains($0) }) { return line }
            return known.contains(line) ? line : "[非协议编号内容]"
        }
        return safe.isEmpty ? "[空响应]" : safe.joined(separator: " / ")
    }
    static func searchIsUnselected(in raw: String) -> Bool {
        let lines = raw.uppercased().replacingOccurrences(of: ">", with: "")
            .components(separatedBy: .newlines)
            .map { $0.trimmingCharacters(in: .whitespaces) }
            .filter { !$0.isEmpty && $0 != "ATDPN" }
        return lines == ["0"] || lines == ["A0"]
    }
    var pollingScale: Double { minimumRequestInterval / 0.1 }
    var minimumRequestInterval: TimeInterval {
        switch family { case .can11, .can29: return 0.1; case .iso9141, .kwp: return 0.2 }
    }
}

struct DiagnosticFrame: Equatable {
    let source: String
    let payload: [UInt8]
}

/// Transport framing only. Service/PID interpretation belongs to data handlers.
enum DiagnosticFrameDecoder {
    static func frames(in raw: String, protocol wireProtocol: VehicleProtocol,
                       reassembleCAN: Bool = false) -> [DiagnosticFrame] {
        if reassembleCAN, wireProtocol.family == .can11 || wireProtocol.family == .can29 {
            return canMessages(in: raw, extended: wireProtocol.family == .can29)
        }
        return raw.uppercased().components(separatedBy: .newlines).compactMap { line in
            let fields = line.split(whereSeparator: { $0.isWhitespace }).map(String.init)
            switch wireProtocol.family {
            case .can11: return can(fields, extended: false)
            case .can29: return can(fields, extended: true)
            case .iso9141: return kLine(fields, kwp: false)
            case .kwp: return kLine(fields, kwp: true)
            }
        }
    }

    private static func bytes(_ fields: [String]) -> [UInt8]? {
        guard fields.allSatisfy({ $0.count == 2 && UInt8($0, radix: 16) != nil }) else { return nil }
        return fields.map { UInt8($0, radix: 16)! }
    }

    private static func canPacket(_ fields: [String], extended: Bool) -> (source: String, bytes: [UInt8])? {
        var fields = fields
        // Some adapters print a 29-bit header as four separate bytes.
        if extended, fields.count >= 5, fields.prefix(4).allSatisfy({ $0.count == 2 }) {
            fields = [fields.prefix(4).joined()] + fields.dropFirst(4)
        }
        guard let header = fields.first, header.count == (extended ? 8 : 3),
              let id = UInt32(header, radix: 16), id <= (extended ? 0x1FFFFFFF : 0x7FF) else { return nil }
        var dataFields = Array(fields.dropFirst())
        if let dlc = dataFields.first, dlc.count == 1 {
            guard let length = Int(dlc, radix: 16), length <= 8,
                  dataFields.count - 1 == length else { return nil }
            dataFields.removeFirst()
        }
        guard let data = bytes(dataFields), !data.isEmpty, data.count <= 8 else { return nil }
        return (header, data)
    }

    private static func can(_ fields: [String], extended: Bool) -> DiagnosticFrame? {
        guard let packet = canPacket(fields, extended: extended) else { return nil }
        return singleFrame(source: packet.source, data: packet.bytes)
    }

    private static func singleFrame(source: String, data: [UInt8]) -> DiagnosticFrame? {
        let pci = data[0]
        guard pci > 0, pci <= 7, data.count >= Int(pci) + 1 else { return nil }
        let trailing = data.dropFirst(Int(pci) + 1)
        // With CAF1 replies are either trimmed or padded to a full CAN frame.
        guard trailing.isEmpty || data.count == 8 else { return nil }
        return DiagnosticFrame(source: source, payload: Array(data.dropFirst().prefix(Int(pci))))
    }

    private struct CANMessage {
        let length: Int
        var payload: [UInt8]
        var sequence: UInt8 = 1
    }

    private static func canMessages(in raw: String, extended: Bool) -> [DiagnosticFrame] {
        var messages: [DiagnosticFrame] = []
        var inProgress: [String: CANMessage] = [:]
        for line in raw.uppercased().components(separatedBy: .newlines) {
            let fields = line.split(whereSeparator: { $0.isWhitespace }).map(String.init)
            guard let (source, data) = canPacket(fields, extended: extended) else { continue }
            let pci = data[0]
            switch pci >> 4 {
            case 0:
                inProgress.removeValue(forKey: source)
                if let message = singleFrame(source: source, data: data) { messages.append(message) }
            case 1:
                inProgress.removeValue(forKey: source)
                guard data.count == 8 else { continue }
                let length = (Int(pci & 0x0F) << 8) | Int(data[1])
                guard (8...512).contains(length) else { continue }
                inProgress[source] = CANMessage(length: length, payload: Array(data.dropFirst(2)))
            case 2:
                guard var message = inProgress.removeValue(forKey: source),
                      pci & 0x0F == message.sequence else { continue }
                let remaining = message.length - message.payload.count
                let bytes = data.dropFirst()
                guard bytes.count == min(7, remaining) || bytes.count == 7 else { continue }
                message.payload.append(contentsOf: bytes.prefix(remaining))
                if message.payload.count == message.length {
                    messages.append(DiagnosticFrame(source: source, payload: message.payload))
                } else {
                    message.sequence = (message.sequence + 1) & 0x0F
                    inProgress[source] = message
                }
            default:
                break
            }
        }
        return messages
    }

    private static func kLine(_ fields: [String], kwp: Bool) -> DiagnosticFrame? {
        guard let data = bytes(fields), data.count >= 5 else { return nil }
        let checksum = data.dropLast().reduce(UInt8(0)) { $0 &+ $1 }
        guard checksum == data.last else { return nil }
        var payloadStart = 3
        if kwp {
            // Physical response to the tester, three-byte addressed KWP header.
            guard data[0] & 0xC0 == 0x80, data[1] == 0xF1 else { return nil }
            var length = Int(data[0] & 0x3F)
            if length == 0 {
                guard data.count >= 6 else { return nil }
                length = Int(data[3]); payloadStart = 4
            }
            guard length > 0, data.count == payloadStart + length + 1 else { return nil }
        } else {
            guard data[0] == 0x48, data[1] == 0x6B else { return nil }
        }
        return DiagnosticFrame(source: String(format: "K:%02X", data[2]),
                               payload: Array(data[payloadStart..<data.count - 1]))
    }
}

struct GenericOBDHandler {
    private(set) var supportedBySource: [String: Set<UInt8>] = [:]
    let wireProtocol: VehicleProtocol

    @discardableResult
    mutating func discover(_ raw: String, base: UInt8) -> Bool {
        let frames = DiagnosticFrameDecoder.frames(in: raw, protocol: wireProtocol)
            .filter { isOBDResponder($0.source) }
        let grouped = Dictionary(grouping: frames, by: \.source)
        var accepted = false
        for (source, replies) in grouped {
            // Conflicting replies from one ECU do not become a combined bitmap.
            guard Set(replies.map(\.payload)).count == 1,
                  base == 0 || supportedBySource[source]?.contains(base) == true,
                  let pids = OBDProtocol.supportedPIDs(payload: replies[0].payload, base: base) else { continue }
            supportedBySource[source, default: []].formUnion(pids)
            accepted = true
        }
        return accepted
    }

    var supportedMetrics: Set<VehicleMetric> {
        Set(VehicleMetric.allCases.filter { source(for: $0) != nil })
    }
    func needsSupportPage(_ base: UInt8) -> Bool {
        supportedBySource.values.contains { $0.contains(base) }
    }
    func source(for metric: VehicleMetric) -> String? {
        let sources = supportedBySource.keys.filter { supportedBySource[$0]!.contains(metric.pid) }
        // Keep the recorded vehicle source; otherwise prefer the standard engine address.
        return sources.sorted { priority($0) < priority($1) }.first
    }
    func value(for metric: VehicleMetric, source: String, raw: String) -> Double? {
        let replies = DiagnosticFrameDecoder.frames(in: raw, protocol: wireProtocol).filter { $0.source == source }
        let payloads = Set(replies.map(\.payload))
        guard payloads.count == 1, let payload = payloads.first else { return nil }
        return OBDProtocol.value(for: metric, payload: payload)
    }
    private func priority(_ source: String) -> String {
        ["7E8", "18DAF110", "K:10"].contains(source) ? "0" + source : "1" + source
    }
    func isOBDResponder(_ source: String) -> Bool {
        switch wireProtocol.family {
        case .can11: return (0x7E8...0x7EF).contains(Int(source, radix: 16) ?? -1)
        case .can29: return source.hasPrefix("18DAF1")
        case .iso9141, .kwp: return source.hasPrefix("K:")
        }
    }
}

/// A profile ID must come from verified vehicle metadata, never the adapter name
/// or CAN address (neither identifies a manufacturer). No private PID is built in.
struct VerifiedVehicleProfile: Equatable {
    let id: String
}

struct ManufacturerRead: Equatable {
    let metric: VehicleMetric
    let profile: VerifiedVehicleProfile
    let wireProtocol: VehicleProtocol
    let source: String
    let request: [UInt8]
    let responsePrefix: [UInt8]
    let byteCount: Int

    init?(metric: VehicleMetric, profile: VerifiedVehicleProfile, wireProtocol: VehicleProtocol,
          source: String, request: [UInt8], byteCount: Int) {
        // Only current-data read services, never actuator/coding/security services.
        guard !profile.id.isEmpty, !source.isEmpty, (1...4).contains(byteCount),
              (request.count == 2 && request.first == 0x21) ||
              (request.count == 3 && request.first == 0x22),
              request.count + byteCount <= 7 else { return nil }
        self.metric = metric; self.profile = profile; self.wireProtocol = wireProtocol
        self.source = source; self.request = request; self.byteCount = byteCount
        self.responsePrefix = [request[0] + 0x40] + request.dropFirst()
    }
}

/// Providers expose only reads validated for a specific vehicle profile. They
/// must use the session's default functional addressing; physical addressing,
/// session changes and multi-frame private reads require a separate future plan.
protocol ManufacturerTelemetryHandler {
    var id: String { get }
    func reads(for profile: VerifiedVehicleProfile, protocol wireProtocol: VehicleProtocol) -> [ManufacturerRead]
    func decode(_ bytes: [UInt8], for read: ManufacturerRead) -> Double?
}

struct TelemetryRoute {
    enum Handler: Equatable { case genericOBD, manufacturer(String) }
    let metric: VehicleMetric
    let source: String
    let handler: Handler
    let request: [UInt8]
    let manufacturerRead: ManufacturerRead?

    var bytes: Data { Data((request.map { String(format: "%02X", $0) }.joined() + "\r").utf8) }
}

/// Final send-boundary allowlist, independent of UI and provider configuration.
enum ReadOnlyRequestPolicy {
    static func allows(command: OBDCommand? = nil, route: TelemetryRoute? = nil, bytes: Data) -> Bool {
        switch (command, route) {
        case (.some(let command), nil):
            let reads = OBDCommand.initialization + [.supported20, .supported40] + FaultCodeKind.allCases.map(\.command)
            return reads.contains(command) && bytes == command.bytes
        case (nil, .some(let route)):
            guard bytes == route.bytes, !route.source.isEmpty else { return false }
            switch route.handler {
            case .genericOBD:
                return route.manufacturerRead == nil && route.request == [0x01, route.metric.pid]
            case .manufacturer(let id):
                guard !id.isEmpty, let read = route.manufacturerRead,
                      read.metric == route.metric, read.source == route.source,
                      read.request == route.request else { return false }
                return (read.request.count == 2 && read.request[0] == 0x21) ||
                       (read.request.count == 3 && read.request[0] == 0x22)
            }
        default: return false
        }
    }
}

/// Data routing is independent of transport routing. Standard data always wins;
/// a registered, exact-profile private read is a fallback only when unsupported.
struct DiagnosticRouter {
    let wireProtocol: VehicleProtocol
    private(set) var generic: GenericOBDHandler
    private let profile: VerifiedVehicleProfile?
    private let manufacturerHandlers: [any ManufacturerTelemetryHandler]

    init(protocol wireProtocol: VehicleProtocol, profile: VerifiedVehicleProfile? = nil,
         manufacturerHandlers: [any ManufacturerTelemetryHandler] = []) {
        self.wireProtocol = wireProtocol
        self.generic = GenericOBDHandler(wireProtocol: wireProtocol)
        self.profile = profile
        let counts = Dictionary(grouping: manufacturerHandlers, by: \.id).mapValues(\.count)
        self.manufacturerHandlers = manufacturerHandlers.filter { counts[$0.id] == 1 }
    }
    @discardableResult
    mutating func discover(_ raw: String, base: UInt8) -> Bool { generic.discover(raw, base: base) }
    var supportedMetrics: Set<VehicleMetric> { Set(VehicleMetric.allCases.filter { route(for: $0) != nil }) }
    func route(for metric: VehicleMetric) -> TelemetryRoute? {
        if let source = generic.source(for: metric) {
            return TelemetryRoute(metric: metric, source: source, handler: .genericOBD,
                                  request: [0x01, metric.pid], manufacturerRead: nil)
        }
        guard let profile else { return nil }
        for handler in manufacturerHandlers {
            if let read = handler.reads(for: profile, protocol: wireProtocol).first(where: {
                $0.metric == metric && $0.profile == profile && $0.wireProtocol == wireProtocol
            }) {
                return TelemetryRoute(metric: metric, source: read.source, handler: .manufacturer(handler.id),
                                      request: read.request, manufacturerRead: read)
            }
        }
        return nil
    }
    func value(for route: TelemetryRoute, raw: String) -> Double? {
        switch route.handler {
        case .genericOBD: return generic.value(for: route.metric, source: route.source, raw: raw)
        case .manufacturer(let id):
            guard let profile, let read = route.manufacturerRead, read.profile == profile,
                  read.wireProtocol == wireProtocol,
                  let handler = manufacturerHandlers.first(where: { $0.id == id }),
                  handler.reads(for: profile, protocol: wireProtocol).contains(read) else { return nil }
            let payloads = Set(DiagnosticFrameDecoder.frames(in: raw, protocol: wireProtocol)
                .filter { $0.source == route.source }.map(\.payload))
            guard payloads.count == 1, let payload = payloads.first,
                  payload.count == read.responsePrefix.count + read.byteCount,
                  payload.starts(with: read.responsePrefix) else { return nil }
            guard let value = handler.decode(Array(payload.dropFirst(read.responsePrefix.count)), for: read), value.isFinite else { return nil }
            return value
        }
    }
}

struct DiagnosticConfiguration {
    var manufacturerHandlers: [any ManufacturerTelemetryHandler] = []
}

enum VehicleDiscoveryError: Error, Equatable {
    case commandRejected, unknownProtocol, missingInitialSupport, noSupportedMetrics, unexpectedCommand
}

/// Pure setup state machine, exercised with full adapter transcripts in tests.
struct VehicleDiscovery {
    static let maximumSearchAttempts = 3
    private let configuration: DiagnosticConfiguration
    private let confirmedProfile: VerifiedVehicleProfile?
    init(configuration: DiagnosticConfiguration = DiagnosticConfiguration(), profile: VerifiedVehicleProfile? = nil) {
        self.configuration = configuration
        self.confirmedProfile = profile
    }
    private(set) var commands = OBDCommand.initialization
    private(set) var index = 0
    private var initialSupport: String?
    private(set) var router: DiagnosticRouter?
    private(set) var searchAttempts = 1
    var nextCommand: OBDCommand? { index < commands.count ? commands[index] : nil }
    var isComplete: Bool { nextCommand == nil }

    mutating func accept(_ raw: String, for command: OBDCommand) throws {
        guard nextCommand == command else { throw VehicleDiscoveryError.unexpectedCommand }
        if command == .supported {
            initialSupport = raw // Decode after ATDPN identifies the framing.
        } else if command == .protocolNumber {
            guard let wireProtocol = VehicleProtocol.detected(in: raw) else {
                if VehicleProtocol.searchIsUnselected(in: raw), restartSearch() { return }
                throw VehicleDiscoveryError.unknownProtocol
            }
            var selected = DiagnosticRouter(protocol: wireProtocol, profile: confirmedProfile,
                                            manufacturerHandlers: configuration.manufacturerHandlers)
            guard let initialSupport, selected.discover(initialSupport, base: 0) else {
                if restartSearch() { return }
                throw VehicleDiscoveryError.missingInitialSupport
            }
            self.initialSupport = nil
            router = selected
            if selected.generic.needsSupportPage(0x20) { commands.append(.supported20) }
        } else if let base = command.supportBase {
            // Optional later support pages may be absent despite advertised bits.
            _ = router?.discover(raw, base: base)
            if base == 0x20, router?.generic.needsSupportPage(0x40) == true { commands.append(.supported40) }
        } else if command == .identify {
            guard raw.uppercased().contains("ELM") || raw.uppercased().contains("STN") || raw.uppercased().contains("OBDLINK") else {
                throw VehicleDiscoveryError.commandRejected
            }
        } else {
            let lines = raw.uppercased().components(separatedBy: .newlines).map { $0.trimmingCharacters(in: .whitespaces) }
            guard lines.contains("OK") else { throw VehicleDiscoveryError.commandRejected }
        }
        index += 1
        if isComplete, router?.supportedMetrics.isEmpty != false { throw VehicleDiscoveryError.noSupportedMetrics }
    }
    private mutating func restartSearch() -> Bool {
        guard searchAttempts < Self.maximumSearchAttempts else { return false }
        searchAttempts += 1
        commands = [.automaticProtocol, .supported, .protocolNumber]
        index = 0
        initialSupport = nil
        router = nil
        return true
    }
}
