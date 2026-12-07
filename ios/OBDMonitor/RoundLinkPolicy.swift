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

/// One acknowledged BLE write at a time; a write that is not confirmed
/// within six seconds starts link recovery.
struct RoundWriteWindow {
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

/// Two quick reconnect attempts, then a slow 30-second retry.
struct RoundReconnectBudget {
    private(set) var attempts = 0
    mutating func reset() { attempts = 0 }
    mutating func take() -> Bool {
        guard attempts < 2 else { return false }
        attempts += 1; return true
    }
    mutating func recoveryDelay() -> TimeInterval { take() ? 0.7 : 30 }
}
