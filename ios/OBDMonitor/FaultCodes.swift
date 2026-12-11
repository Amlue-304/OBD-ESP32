import Foundation

enum FaultCodeKind: UInt8, CaseIterable, Identifiable {
    case confirmed = 0x03, pending = 0x07, permanent = 0x0A

    var id: Self { self }
    var title: String {
        switch self {
        case .confirmed: return "已确认故障码"
        case .pending: return "待定故障码"
        case .permanent: return "永久故障码"
        }
    }
    var command: OBDCommand {
        switch self {
        case .confirmed: return .confirmedFaultCodes
        case .pending: return .pendingFaultCodes
        case .permanent: return .permanentFaultCodes
        }
    }
}

struct FaultCode: Equatable, Hashable, Identifiable {
    let value: String

    init(first: UInt8, second: UInt8) {
        let family = ["P", "C", "B", "U"][Int(first >> 6)]
        value = family + String(format: "%X%X%02X", (first >> 4) & 3, first & 0x0F, second)
    }

    var id: String { value }
    var explanation: String? {
        switch value {
        case "P0691": return "1 号冷却风扇控制电路信号过低"
        default: return nil
        }
    }
}

struct FaultCodeSource: Equatable, Identifiable {
    enum Result: Equatable {
        case codes([FaultCode])
        case noReply
        case invalidReply
        case rejected(UInt8)
    }

    let id: String
    let result: Result
}

struct FaultCodeScan {
    private let handler: GenericOBDHandler
    private(set) var results: [FaultCodeKind: [FaultCodeSource]] = [:]

    init(handler: GenericOBDHandler) { self.handler = handler }

    var next: FaultCodeKind? { FaultCodeKind.allCases.first { results[$0] == nil } }

    mutating func accept(_ raw: String, for kind: FaultCodeKind) {
        guard kind == next else { return }
        let frames = DiagnosticFrameDecoder.frames(in: raw, protocol: handler.wireProtocol, reassembleCAN: true)
        let responses = Dictionary(grouping: frames.filter { frame in
            handler.isOBDResponder(frame.source) && (frame.payload.first == kind.rawValue + 0x40 ||
                frame.payload.starts(with: [0x7F, kind.rawValue]))
        }, by: \.source)
        let sources = Set(handler.supportedBySource.keys).union(responses.keys)
        results[kind] = sources.sorted().map { source in
            let payloads = Set((responses[source] ?? []).map(\.payload))
            return FaultCodeSource(id: source, result: decode(payloads, kind: kind))
        }
    }

    private func decode(_ replies: Set<[UInt8]>, kind: FaultCodeKind) -> FaultCodeSource.Result {
        guard !replies.isEmpty else { return .noReply }
        if replies.count == 1, let reply = replies.first, reply.count == 3, reply[0] == 0x7F {
            return .rejected(reply[2])
        }
        let usesCount = handler.wireProtocol.family == .can11 || handler.wireProtocol.family == .can29
        guard !usesCount || replies.count == 1 else { return .invalidReply }
        var codes = Set<FaultCode>()
        for reply in replies {
            guard reply.first == kind.rawValue + 0x40 else { return .invalidReply }
            let data = Array(reply.dropFirst(usesCount ? 2 : 1))
            guard data.count.isMultiple(of: 2) else { return .invalidReply }
            if usesCount {
                guard reply.count >= 2, Int(reply[1]) * 2 == data.count else { return .invalidReply }
            } else if data.isEmpty {
                return .invalidReply
            }
            for start in stride(from: 0, to: data.count, by: 2) {
                let first = data[start], second = data[start + 1]
                // A zero pair is legacy padding, not a fault code.
                if first == 0 && second == 0 {
                    if usesCount { return .invalidReply }
                    continue
                }
                codes.insert(FaultCode(first: first, second: second))
            }
        }
        return .codes(codes.sorted { $0.value < $1.value })
    }
}
