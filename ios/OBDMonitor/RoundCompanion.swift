import SwiftUI
import CoreBluetooth

/// Owns the round display link: clock sync and fuel calibration.
/// The display advertises this service after 「设置 › 蓝牙 › 手机 App › 连接」.
/// (Map and navigation were retired; see git tag archive/map-navigation.)
final class RoundCompanion: NSObject, ObservableObject, CBCentralManagerDelegate, CBPeripheralDelegate {
    private let service = CBUUID(string: "7D2E0001-18AF-4F22-8A91-557521B978D0")
    /// Version characteristic: reading it returns the protocol capabilities.
    private let versionID = CBUUID(string: "7D2E0002-18AF-4F22-8A91-557521B978D0")
    /// Encrypted command characteristic for clock and fuel packets.
    private let commandID = CBUUID(string: "7D2E0003-18AF-4F22-8A91-557521B978D0")
    private static let expectedVersion = Data([0x4d, 0x4d, 2, 20])
    private static let rememberedPeripheralKey = "OBDMonitor.lastMapPeripheral"

    private enum Operation { case clock, fuelSettings, fuelSampleRequest, fuelSampleRead, fuelLogRequest, fuelLogRead }

    @Published var status = "等待圆盘连接"
    @Published private(set) var ready = false
    @Published private(set) var connecting = false
    @Published private(set) var devices: [CBPeripheral] = []
    @Published private(set) var fuelSyncStatus = "连接圆盘后同步油量设置"
    @Published private(set) var fuelReadStatus = "尚未读取圆盘油量"
    @Published private(set) var fuelReadActive = false
    @Published private(set) var fuelSample: FuelSensorSnapshot?
    @Published private(set) var fuelLogStatus = "连接圆盘后自动同步行程"

    /// Next display run to fetch, and where each page read goes (set by the app root).
    var fuelLogCursor: () -> UInt32 = { 1 }
    /// Returns true while the display holds more runs to fetch.
    var onFuelLogPage: (FuelLogPage) -> Bool = { _ in false }

    private var desiredFuelPacket: Data?
    private var sentFuelPacket: Data?
    private var failedFuelPacket: Data?
    private var inFlightFuelPacket: Data?
    private var fuelReadRequested = false
    private var fuelReadPending = false
    private var fuelLogWanted = false
    private var fuelLogPending = false
    private var fuelLogUnsupported = false
    private var fuelLogFetched = 0
    private var nextFuelLogSyncUptime: TimeInterval = 0
    private var nextClockSyncUptime: TimeInterval = 0

    private var central: CBCentralManager?
    private var peripheral: CBPeripheral?
    private var commandCharacteristic: CBCharacteristic?
    private var operation: Operation?
    private var waitingForWrite = false
    private var wantsLink = false
    private var scanRequested = false
    private var recovering = false
    private var deviceSelection = RoundDeviceSelection()
    private var window = RoundWriteWindow()
    private var reconnectBudget = RoundReconnectBudget()
    private var session = UUID()
    private var scanSelection: DispatchWorkItem?
    private var scanTimeout: DispatchWorkItem?
    private var connectionTimeout: DispatchWorkItem?
    private var writeTimeout: DispatchWorkItem?
    private var scheduledSend: DispatchWorkItem?

    func setFuelPacket(_ packet: Data) {
        guard packet != desiredFuelPacket else { return }
        desiredFuelPacket = packet
        failedFuelPacket = nil
        fuelSyncStatus = ready ? "正在同步油量设置" : "等待圆盘连接"
        sendNext()
    }
    func requestFuelSample() {
        fuelSample = nil
        fuelReadActive = true
        fuelReadRequested = true
        fuelReadPending = false
        fuelReadStatus = ready ? "正在读取圆盘上次油量" : "连接圆盘后读取仪表页缓存"
        sendNext()
    }

    /// Fetch new engine runs from the display now (also done on connect and every 10 minutes).
    func syncFuelLog() {
        guard !fuelLogUnsupported else { return }
        fuelLogWanted = true
        sendNext()
    }

    // MARK: Discovery and connection

    func scan(automatically: Bool = true) {
        guard !ready, !scanRequested, peripheral == nil else { return }
        let remembered = UserDefaults.standard.string(forKey: Self.rememberedPeripheralKey).flatMap(UUID.init(uuidString:))
        deviceSelection = RoundDeviceSelection(remembered: remembered, automatic: automatically)
        session = UUID()
        connecting = true
        devices = []
        scanRequested = true
        if central == nil { central = CBCentralManager(delegate: self, queue: .main) }
        else { scanIfReady() }
    }
    private func scanIfReady() {
        guard scanRequested, let central else { return }
        switch central.state {
        case .poweredOn: break
        case .unknown, .resetting:
            status = "正在准备蓝牙"
            return
        case .poweredOff:
            status = "请开启手机蓝牙"
            return
        default:
            stop()
            status = "请在设置中允许蓝牙"
            return
        }
        status = "正在搜索圆盘"
        // Another app may already hold the link, so include devices that are no longer advertising.
        devices = central.retrieveConnectedPeripherals(withServices: [service])
        chooseDiscoveredDevice()
        guard scanRequested else { return }
        if let id = deviceSelection.preferredIdentifier,
           let device = central.retrievePeripherals(withIdentifiers: [id]).first {
            connect(device, waitForAdvertisement: true)
            return
        }
        central.scanForPeripherals(withServices: [service], options: nil)
        scanTimeout?.cancel()
        let generation = session
        let timeout = DispatchWorkItem { [weak self] in
            guard let self, self.session == generation, self.scanRequested else { return }
            self.scanSelection?.cancel(); self.scanSelection = nil
            self.central?.stopScan()
            self.scanRequested = false
            self.connecting = false
            self.status = self.devices.isEmpty ? "未找到圆盘，请在圆盘「设置 › 蓝牙」连接手机" : "请选择圆盘"
        }
        scanTimeout = timeout
        DispatchQueue.main.asyncAfter(deadline: .now() + 20, execute: timeout)
    }
    private func chooseDiscoveredDevice() {
        let ids = devices.map(\.identifier)
        if let preferred = deviceSelection.preferred(in: ids),
           let device = devices.first(where: { $0.identifier == preferred }) {
            connect(device)
            return
        }
        guard !devices.isEmpty else { return }
        guard deviceSelection.onlyNewDevice(in: ids) != nil else {
            scanSelection?.cancel(); scanSelection = nil
            status = "请选择圆盘"
            return
        }
        guard scanSelection == nil else { return }
        let generation = session
        let task = DispatchWorkItem { [weak self] in
            guard let self, self.session == generation, self.scanRequested,
                  self.deviceSelection.onlyNewDevice(in: self.devices.map(\.identifier)) != nil,
                  let device = self.devices.first else { return }
            self.connect(device)
        }
        scanSelection = task
        DispatchQueue.main.asyncAfter(deadline: .now() + 1.25, execute: task)
    }
    func connect(_ device: CBPeripheral, waitForAdvertisement: Bool = false) {
        guard peripheral == nil else { return }
        scanSelection?.cancel(); scanSelection = nil
        scanTimeout?.cancel(); devices = []; connecting = true; wantsLink = true
        scanRequested = false; central?.stopScan(); peripheral = device; device.delegate = self
        session = UUID(); reconnectBudget.reset()
        status = waitForAdvertisement ? "等待圆盘开启手机连接" : "正在连接圆盘"
        connectSelected(device, waitForAdvertisement: waitForAdvertisement)
    }
    func stop() {
        session = UUID(); recovering = false
        scanSelection?.cancel(); scanSelection = nil
        writeTimeout?.cancel(); connectionTimeout?.cancel(); scanTimeout?.cancel(); scheduledSend?.cancel()
        window.clear()
        connecting = false
        fuelReadRequested = false; fuelReadPending = false; fuelReadActive = false
        fuelLogWanted = false; fuelLogPending = false
        wantsLink = false; scanRequested = false; ready = false; waitingForWrite = false; operation = nil
        nextClockSyncUptime = 0
        central?.stopScan()
        if let peripheral { central?.cancelPeripheralConnection(peripheral) }
        peripheral = nil; commandCharacteristic = nil; devices = []
        status = "圆盘已断开"
    }
    private func armConnectionTimeout() {
        connectionTimeout?.cancel(); let generation = session
        let task = DispatchWorkItem { [weak self] in
            guard let self, self.session == generation, !self.ready else { return }
            self.stop(); self.status = "连接检查超时，请重试"
        }
        connectionTimeout = task; DispatchQueue.main.asyncAfter(deadline: .now() + 30, execute: task)
    }
    private func connectSelected(_ device: CBPeripheral, waitForAdvertisement: Bool = false) {
        connectionTimeout?.cancel()
        // A system-managed pending connection waits for advertising.
        // The service/security watchdog begins only after didConnect.
        if !waitForAdvertisement { armConnectionTimeout() }
        central?.connect(device)
    }
    private func retryDisconnected(_ device: CBPeripheral) {
        connectionTimeout?.cancel(); ready = false; commandCharacteristic = nil
        guard wantsLink else { stop(); status = "圆盘已断开，请重新连接"; return }
        let delay = reconnectBudget.recoveryDelay()
        connecting = true; recovering = true
        status = "等待圆盘，自动重连"
        let generation = session
        DispatchQueue.main.asyncAfter(deadline: .now() + delay) { [weak self] in
            guard let self, self.session == generation, self.wantsLink else { return }
            self.connectSelected(device, waitForAdvertisement: true)
        }
    }
    private func recoverWrite() {
        guard let peripheral, !recovering else { return }
        connecting = true; recovering = true; ready = false; waitingForWrite = false; operation = nil
        window.clear(); writeTimeout?.cancel(); scheduledSend?.cancel()
        status = "圆盘响应超时，正在重连"
        // Wait for the actual disconnect before another write or connection,
        // so a late acknowledgement cannot complete a write in a newer session.
        central?.cancelPeripheralConnection(peripheral)
        let generation = session
        let task = DispatchWorkItem { [weak self] in
            guard let self, self.session == generation, self.recovering, !self.ready else { return }
            self.stop(); self.status = "蓝牙未能恢复，请重新搜索圆盘"
        }
        connectionTimeout?.cancel(); connectionTimeout = task
        DispatchQueue.main.asyncAfter(deadline: .now() + 12, execute: task)
    }

    // MARK: CBCentralManagerDelegate

    func centralManagerDidUpdateState(_ central: CBCentralManager) {
        switch central.state {
        case .poweredOn: scanIfReady()
        default:
            if scanRequested {
                scanSelection?.cancel(); scanSelection = nil
                scanTimeout?.cancel()
                devices = []
                scanIfReady()
            } else if peripheral != nil {
                stop()
                status = "蓝牙连接已中断，请重新连接"
            }
        }
    }
    func centralManager(_ central: CBCentralManager, didDiscover peripheral: CBPeripheral,
                        advertisementData: [String: Any], rssi RSSI: NSNumber) {
        guard scanRequested, !devices.contains(where: { $0.identifier == peripheral.identifier }) else { return }
        devices.append(peripheral)
        chooseDiscoveredDevice()
    }
    func centralManager(_ central: CBCentralManager, didConnect peripheral: CBPeripheral) {
        guard self.peripheral === peripheral else { central.cancelPeripheralConnection(peripheral); return }
        armConnectionTimeout()
        status = "正在检查圆盘服务"; peripheral.discoverServices([service])
    }
    func centralManager(_ central: CBCentralManager, didFailToConnect peripheral: CBPeripheral, error: Error?) {
        guard self.peripheral === peripheral else { return }
        retryDisconnected(peripheral)
    }
    func centralManager(_ central: CBCentralManager, didDisconnectPeripheral peripheral: CBPeripheral, error: Error?) {
        guard self.peripheral === peripheral else { return }
        window.clear(); waitingForWrite = false; operation = nil; writeTimeout?.cancel()
        retryDisconnected(peripheral)
    }

    // MARK: CBPeripheralDelegate

    func peripheral(_ peripheral: CBPeripheral, didDiscoverServices error: Error?) {
        guard self.peripheral === peripheral else { return }
        guard error == nil, let svc = peripheral.services?.first(where: { $0.uuid == service }) else {
            stop(); status = "未找到圆盘服务"; return
        }
        peripheral.discoverCharacteristics(nil, for: svc)
    }
    func peripheral(_ peripheral: CBPeripheral, didModifyServices invalidatedServices: [CBService]) {
        guard self.peripheral === peripheral, invalidatedServices.contains(where: { $0.uuid == service }) else { return }
        session = UUID(); writeTimeout?.cancel(); connectionTimeout?.cancel(); scheduledSend?.cancel()
        waitingForWrite = false; operation = nil; window.clear(); ready = false; commandCharacteristic = nil
        recovering = false
        status = "圆盘服务已更新，正在重新检查连接"
        let generation = session
        let timeout = DispatchWorkItem { [weak self] in
            guard let self, self.session == generation, !self.ready else { return }
            self.recoverWrite()
        }
        connectionTimeout = timeout; DispatchQueue.main.asyncAfter(deadline: .now() + 30, execute: timeout)
        peripheral.discoverServices([service])
    }
    func peripheral(_ peripheral: CBPeripheral, didDiscoverCharacteristicsFor service: CBService, error: Error?) {
        guard self.peripheral === peripheral else { return }
        let characteristics = service.characteristics ?? []
        guard error == nil,
              let version = characteristics.first(where: { $0.uuid == versionID && $0.properties.contains(.read) }),
              let command = characteristics.first(where: {
                  $0.uuid == commandID && $0.properties.contains(.write) && $0.properties.contains(.read)
              }) else { stop(); status = "圆盘固件过旧，请更新固件后重连"; return }
        commandCharacteristic = command
        peripheral.readValue(for: version)
    }
    func peripheral(_ peripheral: CBPeripheral, didUpdateValueFor characteristic: CBCharacteristic, error: Error?) {
        guard self.peripheral === peripheral else { return }
        if characteristic.uuid == versionID, !ready {
            guard error == nil, characteristic.value == Self.expectedVersion else {
                stop(); status = "圆盘协议检查失败，请更新固件后重连"; return
            }
            linkReady(); return
        }
        guard characteristic === commandCharacteristic else { return }
        if operation == .fuelLogRead { finishFuelLogRead(error == nil ? characteristic.value : nil); return }
        guard operation == .fuelSampleRead else { return }
        finishOperation()
        fuelReadPending = false
        if error == nil, let bytes = characteristic.value, let sample = FuelRoundSample.decode(bytes, at: Date()) {
            fuelSample = sample
            let age = Int(Date().timeIntervalSince(sample.date))
            fuelReadStatus = String(format: "圆盘原值 %.1f%% · %d 秒前", sample.percent, age)
        } else { fuelReadStatus = "圆盘无近期读数；请先在仪表页连接 CX" }
        sendNext()
    }
    func peripheral(_ peripheral: CBPeripheral, didWriteValueFor characteristic: CBCharacteristic, error: Error?) {
        guard self.peripheral === peripheral, characteristic === commandCharacteristic,
              ready, waitingForWrite, let op = operation else { return }
        finishOperation()
        switch op {
        case .clock:
            // Retry every minute until the display accepts the time, then hourly.
            if error == nil { nextClockSyncUptime = ProcessInfo.processInfo.systemUptime + 3600 }
        case .fuelSettings:
            if error == nil {
                sentFuelPacket = inFlightFuelPacket
                fuelSyncStatus = "油量设置已同步到圆盘"
            } else {
                failedFuelPacket = inFlightFuelPacket
                fuelSyncStatus = "圆盘未接受油量设置，请更新圆盘固件"
            }
            inFlightFuelPacket = nil
        case .fuelSampleRequest:
            if error == nil { fuelReadPending = true }
            else { fuelReadStatus = "圆盘不支持油量读取，请更新固件" }
        case .fuelLogRequest:
            if error == nil { fuelLogPending = true }
            else { fuelLogWanted = false; fuelLogUnsupported = true; fuelLogStatus = "圆盘固件不支持行程记录，请更新固件" }
        case .fuelSampleRead, .fuelLogRead:
            break
        }
        sendNext()
    }
    private func linkReady() {
        connectionTimeout?.cancel(); recovering = false; ready = true; window.clear(); waitingForWrite = false
        reconnectBudget.reset()
        connecting = false
        if let peripheral { UserDefaults.standard.set(peripheral.identifier.uuidString, forKey: Self.rememberedPeripheralKey) }
        nextClockSyncUptime = 0
        sentFuelPacket = nil; failedFuelPacket = nil; inFlightFuelPacket = nil
        // Each link checks again: the display may have been updated since.
        fuelLogPending = false; fuelLogFetched = 0; fuelLogUnsupported = false
        fuelLogWanted = true; fuelLogStatus = "正在同步行程记录"
        status = "圆盘已连接"
        sendNext()
    }

    private func finishFuelLogRead(_ value: Data?) {
        finishOperation()
        fuelLogPending = false
        guard let value, let page = FuelLogWire.decode(value) else {
            // Older firmware ignores the request and rejects the read.
            fuelLogWanted = false; fuelLogUnsupported = true
            fuelLogStatus = "圆盘固件不支持行程记录，请更新固件"
            sendNext(); return
        }
        if page.record != nil { fuelLogFetched += 1 }
        fuelLogWanted = onFuelLogPage(page)
        if !fuelLogWanted {
            nextFuelLogSyncUptime = ProcessInfo.processInfo.systemUptime + 600
            let driving = page.runOpen ? " · 当前行程记录中" : ""
            fuelLogStatus = (fuelLogFetched > 0 ? "已同步 \(fuelLogFetched) 条新行程" : "行程记录已是最新") + driving
        } else { fuelLogStatus = "正在同步行程记录（\(fuelLogFetched)）" }
        sendNext()
    }

    // MARK: Sending

    private func finishOperation() {
        operation = nil; waitingForWrite = false; window.clear(); writeTimeout?.cancel()
    }
    private func clockSyncPacket() -> Data {
        let now = Date()
        let epoch = UInt32(clamping: Int64(now.timeIntervalSince1970))
        let zone = UInt16(bitPattern: Int16(clamping: TimeZone.current.secondsFromGMT(for: now) / 60))
        var bytes: [UInt8] = [82, 14, 1]
        for shift in stride(from: 0, through: 24, by: 8) { bytes.append(UInt8(truncatingIfNeeded: epoch >> shift)) }
        bytes.append(UInt8(truncatingIfNeeded: zone))
        bytes.append(UInt8(truncatingIfNeeded: zone >> 8))
        bytes.append(bytes.reduce(UInt8(0), ^))
        return Data(bytes)
    }
    /// One acknowledged command at a time: clock first, then fuel reads and settings.
    private func sendNext() {
        guard ready, !recovering else { return }
        let uptime = ProcessInfo.processInfo.systemUptime
        if waitingForWrite {
            if window.expired(at: uptime) { recoverWrite() }
            return
        }
        guard let peripheral, let command = commandCharacteristic else { return }
        var frame: Data?
        if uptime >= nextClockSyncUptime {
            frame = clockSyncPacket(); operation = .clock
            nextClockSyncUptime = uptime + 60
        } else if fuelReadPending {
            operation = .fuelSampleRead
        } else if fuelReadRequested {
            fuelReadRequested = false
            frame = Data([82, 10]); operation = .fuelSampleRequest
        } else if let desiredFuelPacket, desiredFuelPacket != sentFuelPacket, desiredFuelPacket != failedFuelPacket {
            frame = desiredFuelPacket; inFlightFuelPacket = desiredFuelPacket; operation = .fuelSettings
        } else if fuelLogPending {
            operation = .fuelLogRead
        } else if fuelLogWanted || (!fuelLogUnsupported && uptime >= nextFuelLogSyncUptime && nextFuelLogSyncUptime > 0) {
            fuelLogWanted = true
            frame = FuelLogWire.request(from: fuelLogCursor()); operation = .fuelLogRequest
        }
        guard let op = operation else {
            // Idle: wake for the next clock sync.
            scheduledSend?.cancel(); let generation = session
            let task = DispatchWorkItem { [weak self] in
                guard let self, self.session == generation else { return }
                self.sendNext()
            }
            scheduledSend = task
            let wake = min(nextClockSyncUptime, nextFuelLogSyncUptime > 0 ? nextFuelLogSyncUptime : .infinity)
            DispatchQueue.main.asyncAfter(deadline: .now() + min(60, max(1, wake - uptime)), execute: task)
            return
        }
        if let frame, frame.count > peripheral.maximumWriteValueLength(for: .withResponse) {
            operation = nil
            if op == .fuelSettings { failedFuelPacket = frame; inFlightFuelPacket = nil; fuelSyncStatus = "油量设置过大，圆盘无法接收" }
            return
        }
        waitingForWrite = true
        let ticket = window.begin(at: uptime), generation = session
        let task = DispatchWorkItem { [weak self] in
            guard let self, self.session == generation,
                  self.window.expired(at: ProcessInfo.processInfo.systemUptime, ticket: ticket) else { return }
            self.recoverWrite()
        }
        writeTimeout?.cancel(); writeTimeout = task
        DispatchQueue.main.asyncAfter(deadline: .now() + 6.05, execute: task)
        if op == .fuelSampleRead || op == .fuelLogRead { peripheral.readValue(for: command) }
        else if let frame { peripheral.writeValue(frame, for: command, type: .withResponse) }
    }
}
