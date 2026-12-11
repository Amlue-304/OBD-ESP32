import Foundation
import Combine
import CoreBluetooth

struct OBDDevice: Identifiable {
    let id: UUID
    let name: String
    let lastUsed: Bool
}

/// CoreBluetooth delegates, published properties and timers all run on main.
final class OBDConnection: NSObject, ObservableObject, CBCentralManagerDelegate, CBPeripheralDelegate {
    @Published private(set) var status = "未连接"
    @Published private(set) var detail = "连接 OBDLink CX，读取车辆状态"
    @Published private(set) var speed: Int?
    @Published private(set) var lastSample: Date?
    @Published private(set) var updateRate = 0.0
    @Published private(set) var isMonitoring = false
    @Published private(set) var isBusy = false
    @Published private(set) var isDemo = false
    @Published private(set) var demoFixedSpeed: Int?
    @Published private(set) var demoGear: Int?
    @Published private(set) var vehicleProtocol: VehicleProtocol?
    @Published private(set) var devices: [OBDDevice] = []
    @Published private(set) var readings: [VehicleMetric: TelemetryReading] = [:]
    @Published private(set) var supportedMetrics: Set<VehicleMetric> = []
    @Published private(set) var unavailableMetrics: Set<VehicleMetric> = []
    @Published private(set) var fuelGarage = FuelGarage.load()
    @Published private(set) var faultCodeScan: FaultCodeScan?

    private static let service = CBUUID(string: "FFF0")
    private static let notify = CBUUID(string: "FFF1")
    private static let write = CBUUID(string: "FFF2")
    private let rememberedKey = "OBDMonitor.lastPeripheral"
    private var central: CBCentralManager?
    private var peripheral: CBPeripheral?
    private var discovered: [UUID: CBPeripheral] = [:]
    private var writeCharacteristic: CBCharacteristic?
    private var notifyCharacteristic: CBCharacteristic?
    private var timer: Timer?
    private var pollTimer: Timer?
    private var pending: Pending?
    private let diagnosticConfiguration: DiagnosticConfiguration
    private var discovery: VehicleDiscovery
    private var router: DiagnosticRouter?
    private var discoveredSupport = false
    private var scheduler = PollingScheduler()
    private var focus: PollingFocus = .home
    private var invalidByMetric: [VehicleMetric: Int] = [:]
    private var demoStart = 0.0
    private var wantsConnection = false
    private var targetID: UUID?
    private var reconnectBudget = ReconnectBudget()
    private var rate = ResponseRate()
    private var lastRequestStart = 0.0
    private var demoMetrics = Set(VehicleMetric.allCases)

    init(configuration: DiagnosticConfiguration = DiagnosticConfiguration()) {
        diagnosticConfiguration = configuration
        discovery = VehicleDiscovery(configuration: configuration)
        super.init()
    }

    var visibleMetrics: Set<VehicleMetric> {
        TelemetryVisibility.visible(readings: readings, supported: supportedMetrics, unavailable: unavailableMetrics,
                                    focus: focus, now: ProcessInfo.processInfo.systemUptime, intervalScale: vehicleProtocol?.pollingScale ?? 1)
    }
    func shouldDisplay(_ metric: VehicleMetric) -> Bool { visibleMetrics.contains(metric) }

    func value(for metric: CalculatedMetric) -> Double? {
        guard metric.dependencies.isSubset(of: visibleMetrics) else { return nil }
        return metric.reading(from: readings, focus: focus, now: ProcessInfo.processInfo.systemUptime,
                              intervalScale: vehicleProtocol?.pollingScale ?? 1)?.value
    }

    func shouldDisplay(_ item: MetricDisplayItem) -> Bool {
        switch item {
        case .measured(let metric): return shouldDisplay(metric)
        case .calculated(let metric): return value(for: metric) != nil
        }
    }

    private final class Pending {
        let command: OBDCommand?
        let route: TelemetryRoute?
        var buffer = OBDResponseBuffer()
        var acknowledged = false
        var response: String?
        init(command: OBDCommand? = nil, route: TelemetryRoute? = nil) {
            self.command = command; self.route = route
        }
    }

    func value(for metric: VehicleMetric) -> Double? {
        guard let reading = readings[metric],
              reading.isFresh(metric: metric, focus: focus, now: ProcessInfo.processInfo.systemUptime, intervalScale: vehicleProtocol?.pollingScale ?? 1) else { return nil }
        if metric == .fuelLevel, !isDemo, let profile = fuelGarage.active {
            return profile.displayedPercent(for: reading.value)
        }
        return reading.value
    }

    var rawFuelPercent: Double? {
        guard !isDemo, let reading = readings[.fuelLevel],
              reading.isFresh(metric: .fuelLevel, focus: focus, now: ProcessInfo.processInfo.systemUptime,
                              intervalScale: vehicleProtocol?.pollingScale ?? 1) else { return nil }
        return reading.value
    }

    func selectFuelVehicle(_ id: UUID) {
        guard fuelGarage.profiles.contains(where: { $0.id == id }) else { return }
        fuelGarage.selectedID = id
        fuelGarage.save()
    }

    func addFuelVehicle(name: String, tankLiters: Double?) {
        fuelGarage.addVehicle(name, tankLiters: tankLiters)
        fuelGarage.save()
    }

    func setFuelCalibrationEnabled(_ enabled: Bool) {
        fuelGarage.updateActive { $0.calibrationEnabled = enabled }
        fuelGarage.save()
    }

    func setFuelTankLiters(_ liters: Double?) {
        let valid = liters.flatMap { $0.isFinite && $0 > 0 && $0 < 200 ? $0 : nil }
        fuelGarage.updateActive { $0.tankLiters = valid }
        fuelGarage.save()
    }

    /// One page of the display's engine-run log; true while more remain.
    func ingestFuelLog(_ page: FuelLogPage) -> Bool {
        let more = fuelGarage.ingest(page)
        fuelGarage.save()
        return more
    }

    @discardableResult func rememberFuelBefore(_ manualRawPercent: Double? = nil) -> Bool {
        guard let raw = rawFuelPercent ?? manualRawPercent, raw.isFinite, (0...100).contains(raw) else { return false }
        fuelGarage.updateActive { $0.rememberBefore(raw, at: Date()) }
        fuelGarage.save()
        return true
    }

    @discardableResult func recordFullFuel(liters: Double, odometerKm: Double,
                                           manualRawPercent: Double? = nil) -> Bool {
        var recorded = false
        let raw = rawFuelPercent ?? manualRawPercent
        fuelGarage.updateActive { recorded = $0.recordFull(liters: liters, odometerKm: odometerKm,
                                                            rawPercent: raw, at: Date()) }
        if recorded { fuelGarage.save() }
        return recorded
    }

    func stateDescription(for metric: VehicleMetric) -> String {
        if discoveredSupport && !supportedMetrics.contains(metric) { return "车辆未提供" }
        if unavailableMetrics.contains(metric) { return "暂无响应" }
        if value(for: metric) != nil { return isDemo ? "模拟数据" : "实时更新" }
        if readings[metric] != nil { return "数据过期" }
        return isMonitoring || isBusy ? "等待数据" : "未连接"
    }

    func setPollingFocus(_ newFocus: PollingFocus) {
        focus = newFocus
        guard isMonitoring, !isDemo, pending == nil else { return }
        pollTimer?.invalidate()
        scheduleNextPoll()
    }

    func readFaultCodes() {
        guard isMonitoring, !isDemo, let router, faultCodeScan?.next == nil else { return }
        faultCodeScan = FaultCodeScan(handler: router.generic)
        pollTimer?.invalidate()
        scheduleNextPoll()
    }

    func scan(profile: VerifiedVehicleProfile? = nil) {
        stopSession()
        // Vehicle confirmation is scoped to this connection attempt. Reconnects
        // return to generic reads until identity is verified again.
        discovery = VehicleDiscovery(configuration: diagnosticConfiguration, profile: profile)
        isDemo = false
        demoFixedSpeed = nil
        demoGear = nil
        wantsConnection = true
        targetID = nil
        reconnectBudget = ReconnectBudget()
        devices = []
        discovered = [:]
        if central == nil {
            status = "检查蓝牙"
            isBusy = true
            central = CBCentralManager(delegate: self, queue: .main)
        } else {
            beginScan()
        }
    }

    func connect(_ id: UUID) {
        guard wantsConnection, peripheral == nil, let device = discovered[id], let central else { return }
        central.stopScan()
        timer?.invalidate()
        targetID = id
        UserDefaults.standard.set(id.uuidString, forKey: rememberedKey)
        peripheral = device
        device.delegate = self
        status = "连接中"
        detail = "请保持手机靠近 CX"
        isBusy = true
        central.connect(device)
        armTimeout(30, message: "蓝牙连接超时，请检查 CX 是否被其他程序占用")
    }

    func disconnect() {
        wantsConnection = false
        isDemo = false
        demoFixedSpeed = nil
        demoGear = nil
        stopSession()
        status = "未连接"
        detail = "点击连接开始监控"
    }

    func pause() {
        disconnect()
        detail = "监控已暂停，回到前台后可重新连接"
    }

    func startDemo(at fixedSpeed: Int? = nil, metrics: Set<VehicleMetric> = Set(VehicleMetric.allCases)) {
        disconnect()
        isDemo = true
        demoFixedSpeed = fixedSpeed.map { min(max($0, 0), 255) }
        isMonitoring = true
        status = "演示模式"
        detail = "模拟数据 · 未连接车辆"
        demoMetrics = metrics
        supportedMetrics = metrics
        discoveredSupport = true
        demoStart = ProcessInfo.processInfo.systemUptime
        publishDemo()
        pollTimer = Timer.scheduledTimer(withTimeInterval: 0.1, repeats: true) { [weak self] _ in
            guard let self, self.isDemo else { return }
            self.publishDemo()
        }
    }

    func setDemoSpeed(_ value: Int) {
        guard isDemo else { return }
        demoFixedSpeed = min(max(value, 0), 255)
        publishDemo()
    }

    private func beginScan() {
        guard wantsConnection, peripheral == nil, let central else { return }
        guard central.state == .poweredOn else {
            if central.state != .unknown && central.state != .resetting {
                fail(bluetoothMessage(central.state), retry: false)
            }
            return
        }
        status = targetID == nil ? "扫描中" : "重新寻找 CX"
        detail = "请确保 CX 亮灯，其他诊断 App 已退出"
        isBusy = true
        // Some adapters omit service UUIDs in advertisements. Verify GATT after connecting.
        central.scanForPeripherals(withServices: nil,
                                   options: [CBCentralManagerScanOptionAllowDuplicatesKey: false])
        timer?.invalidate()
        timer = Timer.scheduledTimer(withTimeInterval: 12, repeats: false) { [weak self] _ in
            guard let self else { return }
            self.central?.stopScan()
            if self.targetID != nil {
                self.fail("未发现上次连接的 CX", retry: true)
            } else {
                self.isBusy = false
                self.status = self.devices.isEmpty ? "未发现 CX" : "请选择设备"
                self.detail = self.devices.isEmpty ? "检查供电和距离，然后重新扫描" : "从设备列表选择你的 OBDLink CX"
            }
        }
    }

    private func stopSession() {
        reconnectBudget.connectionEnded()
        timer?.invalidate()
        pollTimer?.invalidate()
        timer = nil
        pollTimer = nil
        central?.stopScan()
        devices = []
        discovered = [:]
        let old = peripheral
        peripheral = nil
        old?.delegate = nil
        if let old { central?.cancelPeripheralConnection(old) }
        writeCharacteristic = nil
        notifyCharacteristic = nil
        pending = nil
        faultCodeScan = nil
        discovery = VehicleDiscovery(configuration: diagnosticConfiguration)
        router = nil
        vehicleProtocol = nil
        supportedMetrics = []
        unavailableMetrics = []
        discoveredSupport = false
        readings = [:]
        invalidByMetric = [:]
        scheduler = PollingScheduler()
        speed = nil
        lastSample = nil
        updateRate = 0
        rate = ResponseRate()
        isBusy = false
        isMonitoring = false
    }

    private func fail(_ message: String, retry: Bool) {
        stopSession()
        detail = message
        guard retry, wantsConnection, targetID != nil, let delay = reconnectBudget.nextDelay() else {
            wantsConnection = false
            status = "连接已停止"
            return
        }
        status = "等待重连 \(reconnectBudget.attempts)/\(ReconnectBudget.maximumAttempts)"
        isBusy = true
        timer = Timer.scheduledTimer(withTimeInterval: delay, repeats: false) { [weak self] _ in
            self?.beginScan()
        }
    }

    private func armTimeout(_ seconds: TimeInterval, message: String) {
        timer?.invalidate()
        timer = Timer.scheduledTimer(withTimeInterval: seconds, repeats: false) { [weak self] _ in
            self?.fail(message, retry: true)
        }
    }

    private func send(_ command: OBDCommand) {
        transmit(Pending(command: command), bytes: command.bytes, timeout: command.supportBase != nil ? 30 : 4)
    }

    private func send(_ route: TelemetryRoute) {
        transmit(Pending(route: route), bytes: route.bytes, timeout: 4)
    }

    private func transmit(_ request: Pending, bytes: Data, timeout: TimeInterval) {
        guard wantsConnection, pending == nil, let peripheral, let writeCharacteristic else { return }
        guard ReadOnlyRequestPolicy.allows(command: request.command, route: request.route, bytes: bytes) else {
            fail("请求未通过只读检查", retry: false)
            return
        }
        guard bytes.count <= peripheral.maximumWriteValueLength(for: .withResponse) else {
            fail("设备不支持所需写入长度", retry: false)
            return
        }
        pending = request
        lastRequestStart = ProcessInfo.processInfo.systemUptime
        if let metric = request.route?.metric { scheduler.record(metric, at: lastRequestStart) }
        armTimeout(timeout, message: "车辆响应超时，请确认点火开启；可重新插接 CX 后重试")
        peripheral.writeValue(bytes, for: writeCharacteristic, type: .withResponse)
    }

    private func finishIfReady() {
        guard let current = pending, current.acknowledged, let raw = current.response else { return }
        timer?.invalidate()
        pending = nil
        if let route = current.route {
            let metric = route.metric
            if let value = router?.value(for: route, raw: raw), value.isFinite {
                invalidByMetric[metric] = 0
                publish(metric, value: value)
            } else {
                invalidByMetric[metric, default: 0] += 1
                if invalidByMetric[metric, default: 0] >= 3 {
                    unavailableMetrics.insert(metric)
                    readings.removeValue(forKey: metric)
                }
            }
            scheduleNextPoll()
            return
        }
        guard let command = current.command else { return }
        if let kind = faultCodeScan?.next, command == kind.command {
            faultCodeScan?.accept(raw, for: kind)
            scheduleNextPoll()
            return
        }
        do {
            try discovery.accept(raw, for: command)
        } catch {
            let message: String
            switch error {
            case VehicleDiscoveryError.unknownProtocol:
                message = "协议返回：\(VehicleProtocol.reportSummary(in: raw))。本次识别失败，不代表车辆不支持；请保持点火开启后重新连接"
            case VehicleDiscoveryError.missingInitialSupport: message = "未取得车辆支持清单，请确认车辆点火开启"
            case VehicleDiscoveryError.noSupportedMetrics: message = "车辆未提供当前可显示的监控参数"
            default: message = "适配器初始化失败，请重新连接"
            }
            fail(message, retry: false)
            switch error {
            case VehicleDiscoveryError.unknownProtocol: status = "协议识别失败"
            case VehicleDiscoveryError.noSupportedMetrics: status = "暂无支持的数据"
            case VehicleDiscoveryError.missingInitialSupport: status = "车辆未响应"
            default: break
            }
            return
        }
        if let next = discovery.nextCommand {
            if next == .automaticProtocol && discovery.searchAttempts > 1 {
                status = "正在重新搜索协议（\(discovery.searchAttempts)/\(VehicleDiscovery.maximumSearchAttempts)）"
                detail = "尚未取得有效车辆响应，2 秒后重试；请保持点火开启"
                timer = Timer.scheduledTimer(withTimeInterval: 2, repeats: false) { [weak self] _ in
                    self?.send(next)
                }
            } else {
                send(next)
            }
        } else if let selected = discovery.router {
            router = selected
            vehicleProtocol = selected.wireProtocol
            supportedMetrics = selected.supportedMetrics
            discoveredSupport = true
            isMonitoring = true
            isBusy = false
            status = "实时读取"
            detail = "车辆数据 · OBDLink CX"
            scheduleNextPoll()
        }
    }

    private func scheduleNextPoll() {
        guard wantsConnection, isMonitoring, !isDemo, pending == nil else { return }
        let now = ProcessInfo.processInfo.systemUptime
        // Keep diagnostics and telemetry on the same paced, single-request stream.
        let minimumInterval = vehicleProtocol?.minimumRequestInterval ?? 0.1
        let earliest = max(0.001, minimumInterval - (now - lastRequestStart))
        if let kind = faultCodeScan?.next {
            pollTimer = Timer.scheduledTimer(withTimeInterval: earliest, repeats: false) { [weak self] _ in
                self?.send(kind.command)
            }
            return
        }
        guard let next = scheduler.next(at: now, focus: focus,
                                        available: supportedMetrics.subtracting(unavailableMetrics),
                                        intervalScale: vehicleProtocol?.pollingScale ?? 1) else {
            fail("当前监控参数均未返回有效数据，请重新连接", retry: false)
            return
        }
        let delay = max(next.delay, earliest)
        pollTimer = Timer.scheduledTimer(withTimeInterval: delay, repeats: false) { [weak self] _ in
            guard let self, let route = self.router?.route(for: next.metric) else { return }
            self.send(route)
        }
    }

    private func publish(_ metric: VehicleMetric, value: Double) {
        readings[metric] = TelemetryReading(value: value, uptime: ProcessInfo.processInfo.systemUptime)
        if metric == .speed {
            speed = Int(value)
            lastSample = Date()
            updateRate = rate.record(at: ProcessInfo.processInfo.systemUptime)
        }
        if !isDemo { reconnectBudget.recordValidReply(at: ProcessInfo.processInfo.systemUptime) }
    }

    var demoGearText: String? {
        guard isDemo, let demoGear else { return nil }
        return demoGear == 0 ? "N" : String(demoGear)
    }

    var demoGearDescription: String {
        guard isDemo, let demoGear else { return "尚未接入" }
        return demoGear == 0 ? "模拟空档" : "模拟第 \(demoGear) 档"
    }

    private func publishDemo() {
        let now = ProcessInfo.processInfo.systemUptime
        let elapsed = now - demoStart
        let drive = DemoTelemetry.driveState(elapsed: elapsed, fixedSpeed: demoFixedSpeed)
        demoGear = drive.gear
        let values = DemoTelemetry.values(elapsed: elapsed, drive: drive)
            .filter { demoMetrics.contains($0.key) }
        readings = values.mapValues { TelemetryReading(value: $0, uptime: now) }
        speed = values[.speed].map(Int.init)
        lastSample = values[.speed] == nil ? nil : Date()
        updateRate = values[.speed] == nil ? 0 : rate.record(at: now)
    }

    private func bluetoothMessage(_ state: CBManagerState) -> String {
        switch state {
        case .poweredOff: return "蓝牙已关闭，请在系统设置中开启"
        case .unauthorized: return "蓝牙未授权，请在系统设置中允许 OBD Monitor 使用蓝牙"
        case .unsupported: return "当前设备不支持所需蓝牙功能"
        default: return "蓝牙暂不可用，请稍后重新连接"
        }
    }

    func centralManagerDidUpdateState(_ central: CBCentralManager) {
        guard wantsConnection else { return }
        if central.state == .poweredOn { beginScan() }
        else if central.state != .unknown && central.state != .resetting {
            fail(bluetoothMessage(central.state), retry: false)
        }
    }

    func centralManager(_ central: CBCentralManager, didDiscover device: CBPeripheral,
                        advertisementData: [String: Any], rssi RSSI: NSNumber) {
        guard wantsConnection, peripheral == nil else { return }
        let name = advertisementData[CBAdvertisementDataLocalNameKey] as? String ?? device.name ?? ""
        let services = advertisementData[CBAdvertisementDataServiceUUIDsKey] as? [CBUUID] ?? []
        guard name.uppercased().contains("OBDLINK CX") || services.contains(Self.service) else { return }
        guard discovered[device.identifier] != nil || discovered.count < 32 else { return }
        discovered[device.identifier] = device
        if !devices.contains(where: { $0.id == device.identifier }) {
            devices.append(OBDDevice(id: device.identifier, name: name.isEmpty ? "OBDLink CX" : name,
                                     lastUsed: UserDefaults.standard.string(forKey: rememberedKey) == device.identifier.uuidString))
        }
        if targetID == device.identifier { connect(device.identifier) }
    }

    func centralManager(_ central: CBCentralManager, didConnect device: CBPeripheral) {
        guard device === peripheral, wantsConnection else { return }
        status = "检查设备"
        armTimeout(20, message: "未找到 CX 的蓝牙服务")
        device.discoverServices([Self.service])
    }

    func centralManager(_ central: CBCentralManager, didFailToConnect device: CBPeripheral, error: Error?) {
        guard device === peripheral else { return }
        fail("连接失败：\(error?.localizedDescription ?? "请检查设备")", retry: true)
    }

    func centralManager(_ central: CBCentralManager, didDisconnectPeripheral device: CBPeripheral, error: Error?) {
        guard device === peripheral else { return }
        fail("蓝牙连接已中断，请保持设备供电", retry: true)
    }

    func peripheral(_ device: CBPeripheral, didDiscoverServices error: Error?) {
        guard device === peripheral else { return }
        guard error == nil, let service = device.services?.first(where: { $0.uuid == Self.service }) else {
            fail("设备缺少 CX 通信服务", retry: false)
            return
        }
        device.discoverCharacteristics([Self.notify, Self.write], for: service)
    }

    func peripheral(_ device: CBPeripheral, didDiscoverCharacteristicsFor service: CBService, error: Error?) {
        guard device === peripheral else { return }
        guard error == nil,
              let notify = service.characteristics?.first(where: { $0.uuid == Self.notify }),
              let write = service.characteristics?.first(where: { $0.uuid == Self.write }),
              notify.properties.contains(.notify), write.properties.contains(.write) else {
            fail("设备缺少所需通知或写入能力", retry: false)
            return
        }
        writeCharacteristic = write
        notifyCharacteristic = notify
        status = "等待配对"
        detail = "如出现系统配对提示，请允许"
        armTimeout(90, message: "配对未完成，请重新插接 CX 后连接")
        device.setNotifyValue(true, for: notify)
    }

    func peripheral(_ device: CBPeripheral, didUpdateNotificationStateFor characteristic: CBCharacteristic, error: Error?) {
        guard device === peripheral, characteristic.uuid == Self.notify else { return }
        guard error == nil, characteristic.isNotifying else {
            fail("无法建立加密连接，请重新插接 CX 后重试", retry: false)
            return
        }
        status = "正在识别车辆"
        detail = "请保持车辆点火开启"
        send(OBDCommand.initialization[0])
    }

    func peripheral(_ device: CBPeripheral, didWriteValueFor characteristic: CBCharacteristic, error: Error?) {
        guard device === peripheral, characteristic.uuid == Self.write, let pending else { return }
        guard error == nil else {
            fail("蓝牙写入失败：\(error!.localizedDescription)", retry: true)
            return
        }
        pending.acknowledged = true
        finishIfReady()
    }

    func peripheral(_ device: CBPeripheral, didUpdateValueFor characteristic: CBCharacteristic, error: Error?) {
        guard device === peripheral, characteristic.uuid == Self.notify, let pending else { return }
        guard error == nil, let data = characteristic.value else {
            fail("蓝牙接收失败", retry: true)
            return
        }
        do {
            if let response = try pending.buffer.append(data) {
                guard pending.response == nil else {
                    fail("响应不同步，请重新连接", retry: true)
                    return
                }
                pending.response = response
                finishIfReady()
            }
        } catch {
            fail("响应格式异常，请重新连接", retry: true)
        }
    }
}
