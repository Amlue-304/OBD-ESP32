import SwiftUI
import CoreBluetooth
import CoreLocation
import OSLog

/// Owns the round display connection, location sharing and map transfers.
final class MapCompanion: NSObject, ObservableObject, CBCentralManagerDelegate, CBPeripheralDelegate, CLLocationManagerDelegate {
    private let service = CBUUID(string: "7D2E0001-18AF-4F22-8A91-557521B978D0")
    private let characteristicID = CBUUID(string: "7D2E0002-18AF-4F22-8A91-557521B978D0")
    private let rasterID = CBUUID(string: "7D2E0003-18AF-4F22-8A91-557521B978D0")
    @Published private(set) var phoneMapEnabled = (UserDefaults.standard.object(forKey: "phonePreparedMapEnabled") as? Bool) ?? true
    @Published var phoneMapStatus = "连接圆盘后准备地图"
    @Published var offlineMapsOnly = UserDefaults.standard.bool(forKey: "phoneMapOfflineOnly") {
        didSet { if offlineMapsOnly != oldValue { UserDefaults.standard.set(offlineMapsOnly,forKey: "phoneMapOfflineOnly");cancelRasterPlan();rasterRetry = -.infinity;sendLatest() } }
    }
    private var rasterProbed = false
    private var rasterV2Enabled = false
    private var rasterCapabilities: UInt32 = 0
    @Published private(set) var roundMapPageClosed = false
    private var tileSlots: [Int:PhoneTileKey] = [:]
    private var inventoryNext: Int?
    private var inventoryRead = false
    private var tileWarmTask: Task<Void,Never>?
    private var turnWarmTask: Task<Void,Never>?
    private var turnWarmKey: String?
    private var rasterFlightID: UInt32?
    private var rasterCharacteristic: CBCharacteristic?
    private var rasterRemoteEnabled = false
    private var rasterKnown = false
    private var rasterOperation: UInt8?
    private var nextClockSyncUptime: TimeInterval = 0
    private var rasterCommandEnabled = false
    private var rasterDemand: PhoneMapDemand?
    private var rasterUpload: PhoneMapUpload?
    private var rasterImage: PhoneMapImage?
    private var rasterTask: Task<Void, Never>?
    private var rasterToken = UUID()
    private var rasterPoll: TimeInterval = -.infinity
    private var rasterRetry: TimeInterval = -.infinity
    private var rasterStarted: TimeInterval = 0
    private var rasterTransferSeconds: TimeInterval = 1.2
    private var rasterCredits = 4
    private var rasterUnconfirmed = false
    private var rasterSequence: UInt32 = 0
    private var rasterPreviewGeneration: UInt32?
    private var rasterPreviewImage: PhoneMapImage?
    private var rasterBurstLimit = 12
    private var rasterRewinds = 0
    private var rasterBurst: Int { rasterCapabilities&1 != 0 ? rasterBurstLimit:4 }
    private var rasterDiagnosticError = ""
    private var locationHealth = MapLocationHealth()
    private var lastHealthWrite = -Double.infinity
    private var locationFailures = 0
    private var lastLocationErrorCode: Int?
    private func writeLocationHealth(force: Bool = false) {
        let uptime = ProcessInfo.processInfo.systemUptime
        guard sharing, force || uptime-lastHealthWrite >= 5 else { return }
        lastHealthWrite = uptime
        var report: [String: Any] = locationHealth.counters
        report["location_failures"] = locationFailures; report["uptime"] = uptime
        report["bluetooth_ready"] = ready; report["sharing"] = sharing
        report["callback_gap_ms"] = locationHealth.callbackGapMs
        report["input_accuracy_m"] = locationHealth.inputAccuracy
        report["input_source_age_ms"] = locationHealth.inputAgeMs
        report["last_location_error_code"] = lastLocationErrorCode
        report["reroute_cooldown_ms"] = Int(rerouteRetry.cooldownRemaining(at: uptime)*1000)
        if let last = locationHealth.lastCallback { report["callback_age_ms"] = max(0, Int(Date().timeIntervalSince(last)*1000)) }
        if let fix = lastLocation {
            report["source_age_ms"] = Int(Date().timeIntervalSince(fix.timestamp)*1000)
            report["accuracy_m"] = fix.horizontalAccuracy
            report["source_valid"] = sample(fix).valid(at: Date())
            report["reroute_waiting_for_movement"] = rerouteRetry.waitingForMovement(at: sample(fix))
        }
        report["navigation_match"] = tracker.health.reason
        report["route_distance_m"] = tracker.health.nearestMeters
        report["heading_difference_deg"] = tracker.health.headingDifference
        report["navigation_off_route"] = navigationGuidance.offRoute
        let directory = FileManager.default.urls(for: .applicationSupportDirectory, in: .userDomainMask)[0]
            .appendingPathComponent("PhoneMapPrototype-v1", isDirectory: true)
        try? FileManager.default.createDirectory(at: directory, withIntermediateDirectories: true)
        if let data = try? JSONSerialization.data(withJSONObject: report, options: [.sortedKeys]) {
            try? data.write(to: directory.appendingPathComponent("location-health.json"), options: .atomic)
        }
    }
    private func rasterDiagnostic(_ event: String) {
        let directory = FileManager.default.urls(for: .applicationSupportDirectory, in: .userDomainMask)[0].appendingPathComponent("PhoneMapPrototype-v1", isDirectory: true)
        try? FileManager.default.createDirectory(at: directory, withIntermediateDirectories: true)
        var report: [String: Any] = ["event": event, "status": phoneMapStatus, "enabled": phoneMapEnabled,
            "ready": ready, "sharing": sharing, "characteristic": rasterCharacteristic != nil, "known": rasterKnown,
            "remote_enabled": rasterRemoteEnabled, "error": rasterDiagnosticError, "uptime": ProcessInfo.processInfo.systemUptime]
        if let loc = lastLocation { report["fix_age_ms"] = Int(Date().timeIntervalSince(loc.timestamp)*1000);report["fix_valid"] = sample(loc).valid(at: Date()) }
        if let anchor = lastMapAnchor { report["map_anchor_age_ms"] = Int(Date().timeIntervalSince(anchor.timestamp)*1000);report["map_anchor_available"] = sample(anchor).usableForBasemap(at: Date()) }
        report["cached_slots"] = tileSlots.count;report["map_protocol"] = rasterDemand?.version ?? 0
        report["burst"] = rasterBurst;report["rewinds"] = rasterRewinds
        if let demand = rasterDemand { report["remote_state"] = demand.state;report["received"] = demand.received;report["length"] = demand.length;report["generation"] = demand.generation }
        if let upload = rasterUpload { report["phase"] = upload.phase;report["offset"] = upload.offset;report["bytes"] = upload.image.bytes.count }
        if let data = try? JSONSerialization.data(withJSONObject: report, options: [.sortedKeys]) { try? data.write(to: directory.appendingPathComponent("transport-status.json"), options: .atomic) }
    }
    @Published var status = "等待圆盘连接"
    @Published private(set) var fuelSyncStatus = "连接圆盘后同步油量设置"
    @Published private(set) var fuelReadStatus = "尚未读取圆盘油量"
    @Published private(set) var fuelReadActive = false
    @Published private(set) var fuelSample: FuelSensorSnapshot?
    private var desiredFuelPacket: Data?
    private var sentFuelPacket: Data?
    private var failedFuelPacket: Data?
    private var inFlightFuelPacket: Data?
    private var fuelReadRequested = false
    private var fuelReadPending = false
    @Published var devices: [CBPeripheral] = []
    @Published private(set) var connecting = false
    @Published private(set) var mapStyle = MapVisualStyle(rawValue: UInt8(clamping: UserDefaults.standard.integer(forKey: "phoneMapStyle"))) ?? .coastNeon
    @Published private(set) var mapStyleStatus = "连接圆盘后同步"
    private var styleControl = MapStyleControl(preferred: (UserDefaults.standard.object(forKey: "phoneMapStyle") as? Int).flatMap { MapVisualStyle(rawValue: UInt8(clamping: $0)) })
    private var styleWriteValue: MapVisualStyle?
    private var demoControl = MapDemoControl()
    @Published private(set) var demoMode: MapDemoMode = .stopped
    @Published private(set) var demoStatus = "连接圆盘后可模拟行驶"
    var canControlDemo: Bool { ready && sharing && !roundMapPageClosed && rasterCharacteristic != nil && demoControl.supported == true }
    var demoChanging: Bool { demoControl.pending }
    @Published var ready = false
    @Published var sharing = false
    @Published var destination: NavDestination?
    @Published var currentCoordinate: NavCoordinate?
    @Published var plannedRoute: NavRoute?
    @Published var navigationActive = false
    @Published var navigationPlanning = false
    @Published private(set) var routeComparison: NavRouteComparison?
    @Published private(set) var activeRoutePreference: NavRoutePreference?
    @Published var navigationStatus = "选择目的地以预览路线"
    @Published private(set) var navigationStarting = false
    @Published var navigationGuidance = NavGuidance()
    @Published var navigationUploadProgress = 1.0
    private var navigationTask: Task<Void, Never>?
    private var navigationTaskID = UUID()
    private var navigationStart = MapNavigationStart()
    private var tracker = NavProgressTracker()
    private var transfer = NavTransfer()
    private var routeID: UInt16 = 0
    private var guideSequence: UInt16 = 0
    private var inFlightNavigation: (generation: UInt64, op: UInt8, probeVersion: UInt8)?
    private var lastGuideUptime: TimeInterval = -.infinity
    private var lastGuidedSample: UInt16?
    private var lastRouteRequest: TimeInterval = -.infinity
    private var rerouteRetry = NavRerouteRetry()
    private let navigationLog = Logger(subsystem: "org.example.esp32obd", category: "Navigation")
    private var navigationProtocol: UInt8?
    private var central: CBCentralManager?
    private var peripheral: CBPeripheral?
    private var characteristic: CBCharacteristic?
    private let location = CLLocationManager()
    private var waitingForWrite = false
    private var wantsSharing = false
    private var scanRequested = false
    private static let rememberedPeripheralKey = "OBDMonitor.lastMapPeripheral"
    private var deviceSelection = RoundDeviceSelection()
    private var scanSelection: DispatchWorkItem?
    private var lastLocation: CLLocation?
    private var lastMapAnchor: CLLocation?
    private var sampleSequence: UInt16 = 0
    private var packetVersion = 1
    private var sentTimestamp: Date?
    private var sentInvalid = false
    private var roadMatchTask: Task<Void, Never>?
    private var roadMatchWait: (sequence: UInt16, deadline: TimeInterval)?
    private var roadMatchPose: (sequence: UInt16, bytes: Data)?
    private var roadMatchRejected = false
    private var canSendRoadMatch: Bool {
        phoneMapEnabled && rasterRemoteEnabled && !roundMapPageClosed && mapStyle != .greenRadar &&
        !roadMatchRejected && rasterCapabilities & PhoneMapDemand.roadMatchCapability != 0 && rasterCharacteristic != nil &&
        (peripheral?.maximumWriteValueLength(for: .withResponse) ?? 0) >= 32
    }
    private var window = MapWriteWindow()
    private var reconnectBudget = MapReconnectBudget()
    private var recovering = false
    private var session = UUID()
    private var writeTimeout: DispatchWorkItem?
    private var connectionTimeout: DispatchWorkItem?
    private var scanTimeout: DispatchWorkItem?
    private var scheduledSend: DispatchWorkItem?
    private var heartbeat: Timer?
    private var lastSentUptime: TimeInterval = -.infinity

    var offlineAreaCenter: NavCoordinate? {
        guard let loc = lastLocation, sample(loc).usableForRoutePlanning(at: Date()) else { return nil }
        return NavCoordinate(latitude: loc.coordinate.latitude, longitude: loc.coordinate.longitude)
    }

    override init() {
        super.init()
        if !phoneMapEnabled { phoneMapStatus = "使用圆盘 Wi-Fi 地图" }
        location.delegate = self
        location.desiredAccuracy = kCLLocationAccuracyBestForNavigation
        location.distanceFilter = kCLDistanceFilterNone
        location.activityType = .automotiveNavigation
        location.pausesLocationUpdatesAutomatically = false
        location.showsBackgroundLocationIndicator = true
    }
    func setFuelPacket(_ packet: Data) {
        guard packet != desiredFuelPacket else { return }
        desiredFuelPacket = packet
        failedFuelPacket = nil
        fuelSyncStatus = "等待圆盘连接"
        sendLatest()
    }
    func requestFuelSample() {
        fuelSample = nil
        fuelReadActive = true
        fuelReadRequested = true
        fuelReadPending = false
        fuelReadStatus = ready ? "正在读取圆盘上次油量" : "连接圆盘后读取仪表页缓存"
        sendLatest()
    }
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
        // A separate app may already hold the link, so include devices that are no longer advertising.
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
            self.scanSelection?.cancel()
            self.scanSelection = nil
            self.central?.stopScan()
            self.scanRequested = false
            self.connecting = false
            self.status = self.devices.isEmpty ? "未找到圆盘，请确认圆盘已开机" : "请选择圆盘"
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
            scanSelection?.cancel()
            scanSelection = nil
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
        scanTimeout?.cancel(); devices = []; connecting = true; wantsSharing = true
        scanRequested = false; central?.stopScan(); peripheral = device; device.delegate = self
        session = UUID(); reconnectBudget.reset()
        status = waitForAdvertisement ? "等待圆盘开机" : "正在连接圆盘"
        connectSelected(device, waitForAdvertisement: waitForAdvertisement)
    }
    func startSharing() {
        guard ready else { return }
        wantsSharing = true
        switch location.authorizationStatus {
        case .notDetermined: location.requestWhenInUseAuthorization()
        case .authorizedWhenInUse, .authorizedAlways:
            sharing = true; reconnectBudget.reset(); status = "正在等待定位"
            location.allowsBackgroundLocationUpdates = true
            location.startUpdatingLocation()
            heartbeat?.invalidate()
            let timer = Timer(timeInterval: 2, repeats: true) { [weak self] _ in
                self?.continueNavigationStart()
                self?.requestRerouteIfDue()
                self?.sendLatest()
            }
            RunLoop.main.add(timer, forMode: .common)
            heartbeat = timer
        default: status = "校时可用 · 导航需要定位权限"
        }
    }
    func selectMapStyle(_ style: MapVisualStyle) {
        guard styleControl.desired != style || styleControl.failed else { return }
        mapStyle = style
        UserDefaults.standard.set(Int(style.rawValue), forKey: "phoneMapStyle")
        styleControl.select(style)
        cancelRasterPlan(); rasterPoll = -.infinity
        updateMapStyleStatus(); sendLatest()
    }
    func setDemoMode(_ mode: MapDemoMode) {
        guard canControlDemo, mode == .stopped || !navigationActive else { return }
        demoControl.select(mode)
        updateDemoStatus();sendLatest()
    }
    private func updateDemoStatus() {
        if !ready { demoStatus = "连接圆盘后可模拟行驶" }
        else if demoControl.supported == nil { demoStatus = "正在检查圆盘模拟功能" }
        else if demoControl.supported == false { demoStatus = "圆盘需要更新固件" }
        else if demoControl.failed { demoStatus = "圆盘未确认，请重试" }
        else if demoControl.pending { demoStatus = "正在同步模拟状态…" }
        else { demoStatus = demoMode == .paused ? "模拟已暂停" : demoMode == .playing ? "圆盘正在模拟行驶" : "可在停车时预览模拟路线" }
    }
    private func updateMapStyleStatus() {
        if !ready { mapStyleStatus = "连接圆盘后同步" }
        else if styleControl.failed { mapStyleStatus = "圆盘未确认，请点卡片重试" }
        else if styleControl.supported == false { mapStyleStatus = "圆盘需要更新固件后才能从 App 切换" }
        else if styleControl.pending { mapStyleStatus = "正在切换…" }
        else if styleControl.confirmed == styleControl.desired, let value = styleControl.confirmed { mapStyleStatus = "圆盘已应用「\(value.title)」" }
        else { mapStyleStatus = "正在检查圆盘模式" }
    }
    func stop() {
        resetRasterSession()
        cancelNavigationWork();navigationActive = false;transfer.replace([]);navigationUploadProgress = 1
        routeComparison = nil;activeRoutePreference = nil;plannedRoute = nil
        navigationStatus = "连接圆盘后可预览路线"
        inFlightNavigation = nil;currentCoordinate = nil
        session = UUID(); recovering = false
        scanSelection?.cancel(); scanSelection = nil
        writeTimeout?.cancel(); connectionTimeout?.cancel(); scanTimeout?.cancel(); scheduledSend?.cancel(); window.clear()
        connecting = false
        fuelReadRequested = false; fuelReadPending = false; fuelReadActive = false
        wantsSharing = false; scanRequested = false; sharing = false; ready = false; waitingForWrite = false
        location.stopUpdatingLocation(); central?.stopScan()
        location.allowsBackgroundLocationUpdates = false
        heartbeat?.invalidate(); heartbeat = nil; lastLocation = nil;lastMapAnchor = nil; lastSentUptime = -.infinity; sentTimestamp = nil; sentInvalid = false
        nextClockSyncUptime = 0
        if let peripheral { central?.cancelPeripheralConnection(peripheral) }
        peripheral = nil; characteristic = nil; devices = []
        status = "已停止定位分享"
    }
    func centralManagerDidUpdateState(_ central: CBCentralManager) {
        switch central.state {
        case .poweredOn: scanIfReady()
        case .unknown, .resetting, .poweredOff:
            if scanRequested {
                scanSelection?.cancel(); scanSelection = nil
                scanTimeout?.cancel()
                devices = []
                scanIfReady()
            } else if peripheral != nil {
                stop()
                status = "蓝牙连接已中断，请重新连接"
            }
        default:
            if scanRequested { scanIfReady() }
            else if peripheral != nil {
                stop()
                status = "蓝牙连接已中断，请重新连接"
            }
        }
    }
    func centralManager(_ central: CBCentralManager, didDiscover peripheral: CBPeripheral, advertisementData: [String: Any], rssi RSSI: NSNumber) {
        guard scanRequested else { return }
        guard !devices.contains(where: { $0.identifier == peripheral.identifier }) else { return }
        devices.append(peripheral)
        chooseDiscoveredDevice()
    }
    func centralManager(_ central: CBCentralManager, didConnect peripheral: CBPeripheral) {
        guard self.peripheral === peripheral else { central.cancelPeripheralConnection(peripheral); return }
        armConnectionTimeout()
        status = "正在检查圆屏服务"; peripheral.discoverServices([service])
    }
    func centralManager(_ central: CBCentralManager, didFailToConnect peripheral: CBPeripheral, error: Error?) {
        guard self.peripheral === peripheral else { return }
        retryDisconnected(peripheral)
    }
    func centralManager(_ central: CBCentralManager, didDisconnectPeripheral peripheral: CBPeripheral, error: Error?) {
        guard self.peripheral === peripheral else { return }
        window.clear(); waitingForWrite = false; writeTimeout?.cancel();resetRasterSession()
        retryDisconnected(peripheral)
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
        // A single system-managed pending connection waits for advertising.
        // The service/security watchdog begins only after didConnect.
        if !waitForAdvertisement { armConnectionTimeout() }
        central?.connect(device)
    }
    private func retryDisconnected(_ device: CBPeripheral) {
        connectionTimeout?.cancel(); ready = false; characteristic = nil
        if wantsSharing {
            let delay = reconnectBudget.recoveryDelay()
            connecting = true
            recovering = true; status = "等待圆盘，自动重连"
            let generation = session
            DispatchQueue.main.asyncAfter(deadline: .now() + delay) { [weak self] in
                guard let self, self.session == generation, self.wantsSharing else { return }
                self.connectSelected(device, waitForAdvertisement: true)
            }
        } else { stop(); status = "圆屏已断开，请重新连接" }
    }
    private func recoverWrite() {
        guard let peripheral, !recovering else { return }
        connecting = true
        recovering = true; ready = false; waitingForWrite = false; window.clear()
        writeTimeout?.cancel(); scheduledSend?.cancel()
        status = "定位传输超时，正在重连圆屏"
        // Wait for actual disconnect before another write/connection. This
        // prevents a late ACK from completing a write in a newer session.
        central?.cancelPeripheralConnection(peripheral)
        let generation = session
        let task = DispatchWorkItem { [weak self] in
            guard let self, self.session == generation, self.recovering, !self.ready else { return }
            self.stop(); self.status = "蓝牙未能恢复，请重新搜索圆盘"
        }
        connectionTimeout?.cancel(); connectionTimeout = task
        DispatchQueue.main.asyncAfter(deadline: .now() + 12, execute: task)
    }
    func peripheral(_ peripheral: CBPeripheral, didDiscoverServices error: Error?) {
        guard self.peripheral === peripheral else { return }
        guard error == nil, let svc = peripheral.services?.first(where: { $0.uuid == service }) else { stop(); status = "未找到地图服务"; return }
        peripheral.discoverCharacteristics(nil, for: svc)
    }
    func peripheral(_ peripheral: CBPeripheral, didModifyServices invalidatedServices: [CBService]) {
        guard self.peripheral === peripheral, invalidatedServices.contains(where: { $0.uuid == service }) else { return }
        session = UUID();writeTimeout?.cancel();connectionTimeout?.cancel();scheduledSend?.cancel()
        waitingForWrite = false;window.clear();ready = false;characteristic = nil;resetRasterSession()
        recovering = false
        status = "圆盘服务已更新，正在重新检查连接"
        let generation = session
        let timeout = DispatchWorkItem { [weak self] in
            guard let self, self.session == generation, !self.ready else { return }
            self.recoverWrite()
        }
        connectionTimeout = timeout;DispatchQueue.main.asyncAfter(deadline: .now()+30, execute: timeout)
        peripheral.discoverServices([service])
    }
    func peripheral(_ peripheral: CBPeripheral, didDiscoverCharacteristicsFor service: CBService, error: Error?) {
        guard self.peripheral === peripheral else { return }
        guard error == nil, let chr = service.characteristics?.first(where: { $0.uuid == characteristicID && $0.properties.contains(.write) }) else { stop(); status = "未找到定位接收功能"; return }
        characteristic = chr; packetVersion = 1
        rasterCharacteristic = service.characteristics?.first { $0.uuid == rasterID && $0.properties.contains(.write) && $0.properties.contains(.read) }
        if chr.properties.contains(.read) { peripheral.readValue(for: chr) }
        else { linkReady() }
    }
    func peripheral(_ peripheral: CBPeripheral, didUpdateValueFor characteristic: CBCharacteristic, error: Error?) {
        if self.peripheral === peripheral, characteristic === rasterCharacteristic, rasterOperation == 11 {
            rasterOperation = nil;waitingForWrite = false;window.clear();writeTimeout?.cancel()
            fuelReadPending = false
            if error == nil, let bytes = characteristic.value,
               let sample = FuelRoundSample.decode(bytes, at: Date()) {
                fuelSample = sample
                let age = Int(Date().timeIntervalSince(sample.date))
                fuelReadStatus = String(format: "圆盘原值 %.1f%% · %d 秒前", sample.percent, age)
            } else { fuelReadStatus = "圆盘无近期读数；请先在仪表页连接 CX" }
            sendLatest();return
        }
        if self.peripheral === peripheral, characteristic === rasterCharacteristic, rasterOperation == 4 {
            rasterOperation = nil;waitingForWrite = false;window.clear();writeTimeout?.cancel()
            if error == nil, let value = characteristic.value, let item = PhoneTileInventory(value), inventoryRead, item.slot == inventoryNext {
                tileSlots[item.slot] = item.key;inventoryRead = false
                inventoryNext = item.slot < 15 ? item.slot+1:nil
                if inventoryNext == nil { rasterPoll = -.infinity }
            } else if error == nil, let value = characteristic.value, let demand = PhoneMapDemand(value), !inventoryRead { acceptRasterDemand(demand) }
            else { rasterDiagnosticError = error.map { "read \(($0 as NSError).domain) \(($0 as NSError).code)" } ?? "invalid read status";failRaster() }
            sendLatest();return
        }
        guard self.peripheral === peripheral, characteristic.uuid == characteristicID, !ready else { return }
        guard error == nil, characteristic.value == Data([0x4d, 0x4d, 2, 20]) else {
            stop(); status = "圆盘协议检查失败，请更新固件后重连"; return
        }
        packetVersion = 2; linkReady()
    }
    private func linkReady() {
        connectionTimeout?.cancel(); recovering = false; ready = true; window.clear(); waitingForWrite = false
        reconnectBudget.reset()
        connecting = false
        updateMapStyleStatus()
        if let peripheral { UserDefaults.standard.set(peripheral.identifier.uuidString, forKey: Self.rememberedPeripheralKey) }
        sentTimestamp = nil; sentInvalid = false; lastSentUptime = -.infinity
        nextClockSyncUptime = 0
        rasterRemoteEnabled = false;rasterKnown = false;rasterPoll = -.infinity;rasterDemand = nil
        sentFuelPacket = nil; failedFuelPacket = nil; inFlightFuelPacket = nil
        if phoneMapEnabled && rasterCharacteristic == nil { phoneMapStatus = "圆盘不支持手机地图，请更新固件" }
        navigationProtocol = nil
        if navigationActive, let route = plannedRoute { queueRoute(route) }
        inFlightNavigation = nil
        if wantsSharing {
            if sharing { status = "定位连接已恢复"; sendLatest() }
            else { startSharing() }
        } else { status = "圆盘已连接" }
        sendLatest()
    }
    func peripheral(_ peripheral: CBPeripheral, didWriteValueFor characteristic: CBCharacteristic, error: Error?) {
        guard self.peripheral === peripheral else { return }
        if characteristic === rasterCharacteristic, ready, waitingForWrite, let op = rasterOperation, op != 4 {
            rasterOperation = nil;waitingForWrite = false;window.clear();writeTimeout?.cancel()
            if op == 9 {
                if error == nil {
                    sentFuelPacket = inFlightFuelPacket
                    fuelSyncStatus = "油量设置已同步到圆盘"
                } else {
                    failedFuelPacket = inFlightFuelPacket
                    fuelSyncStatus = "圆盘未接受油量设置，请更新圆盘固件"
                }
                inFlightFuelPacket = nil
            }
            else if op == 10 {
                if error == nil { fuelReadPending = true }
                else { fuelReadStatus = "圆盘不支持油量读取，请更新固件" }
            }
            else if op == 12 {
                if error != nil {
                    roadMatchRejected = true
                    sentTimestamp = nil
                    lastSentUptime = -.infinity
                }
            }
            else if op == 8 {
                if error != nil && styleWriteValue == styleControl.desired { styleControl.rejected() }
                styleWriteValue = nil
                rasterKnown = false; rasterPoll = -.infinity; updateMapStyleStatus()
            }
            else if op == 13 {
                if error != nil { demoControl.rejected() }
                rasterPoll = -.infinity;updateDemoStatus()
            }
            else if op == 14 {
                if error == nil { nextClockSyncUptime = ProcessInfo.processInfo.systemUptime + 3600 }
            }
            else if op == 7 { rasterProbed = true;rasterPoll = -.infinity }
            else if op == 6 && error == nil { inventoryRead = true }
            else if let error { rasterDiagnosticError = "write op \(op): \((error as NSError).domain) \((error as NSError).code)";failRaster() }
            else if op == 0 { rasterRemoteEnabled = rasterCommandEnabled;rasterV2Enabled = rasterDemand?.version == 2 && rasterCommandEnabled;rasterPoll = -.infinity }
            else if rasterFlightID == rasterUpload?.image.id { rasterUpload?.acknowledge();if op == 1 { rasterCredits = rasterBurst;rasterUnconfirmed = false } }
            sendLatest();return
        }
        guard self.characteristic === characteristic, characteristic.uuid == characteristicID, ready, waitingForWrite else { return }
        waitingForWrite = false; window.clear(); writeTimeout?.cancel()
        if let flight = inFlightNavigation {
            inFlightNavigation = nil
            if flight.generation != transfer.generation { sendLatest();return }
            if flight.probeVersion > 1 {
                // Older firmware can reject the optional probes and still accept N1.
                if error == nil { navigationProtocol = max(navigationProtocol ?? 1, flight.probeVersion) }
                else if flight.probeVersion == 2 && navigationProtocol == nil { navigationProtocol = 1 }
                transfer.acknowledge(generation: flight.generation)
                sendLatest(); return
            }
            if error != nil {
                if navigationActive && flight.op != 0 && flight.op != 5 {
                    transfer.retryAfterWriteError()
                    navigationUploadProgress = transfer.progress
                    lastGuideUptime = -.infinity
                    navigationStatus = transfer.failed ? "圆屏路线同步失败，手机导航继续" : "正在重新同步圆屏路线"
                    navigationLog.notice("Route sync write failed. Operation: \(flight.op, privacy: .public). Retry exhausted: \(self.transfer.failed, privacy: .public)")
                } else {
                    cancelNavigationWork(); navigationActive = false
                    activeRoutePreference = nil; plannedRoute = nil
                    transfer.replace([]); navigationUploadProgress = 1
                    navigationStatus = flight.op == 0 ? "此圆盘尚不支持导航，请更新圆盘固件；定位分享仍可使用" : "圆屏未确认结束导航"
                }
                sendLatest(); return
            }
            if flight.op != 4 && flight.op != 6 && flight.op != 7 {
                transfer.acknowledge(generation: flight.generation); navigationUploadProgress = transfer.progress
            }
            if navigationActive, flight.op == 3, !navigationPlanning,
               !navigationGuidance.offRoute, !navigationGuidance.paused, !navigationGuidance.arrived {
                navigationStatus = "导航中"
            }
            sendLatest()
        } else if error != nil { recoverWrite() } else { sendLatest() }
    }
    func locationManagerDidChangeAuthorization(_ manager: CLLocationManager) {
        if wantsSharing && !sharing && (manager.authorizationStatus == .authorizedWhenInUse || manager.authorizationStatus == .authorizedAlways) { startSharing() }
        if wantsSharing && (manager.authorizationStatus == .denied || manager.authorizationStatus == .restricted) {
            sharing = false
            location.stopUpdatingLocation()
            location.allowsBackgroundLocationUpdates = false
            lastLocation = nil; lastMapAnchor = nil; currentCoordinate = nil
            heartbeat?.invalidate(); heartbeat = nil
            cancelRasterPlan()
            cancelNavigationWork()
            status = "校时可用 · 导航需要定位权限"
            sendLatest()
        }
    }
    func locationManager(_ manager: CLLocationManager, didFailWithError error: Error) {
        guard sharing else { return }
        locationFailures += 1; lastLocationErrorCode = (error as NSError).code; writeLocationHealth(force: true)
        if let lastLocation, sample(lastLocation).valid(at: Date()) { return }
        sendLatest()
    }
    func locationManager(_ manager: CLLocationManager, didUpdateLocations locations: [CLLocation]) {
        guard sharing else { return }
        let now = Date()
        locationHealth.observe(locations.map { sample($0) }, newerThan: lastLocation?.timestamp, at: now)
        let loc = locations.filter { sample($0).valid(at: now) }
            .max { $0.timestamp < $1.timestamp }
        guard let loc, lastLocation.map({ loc.timestamp > $0.timestamp }) ?? true else {
            // Rejected observations cannot erase or extend an accepted fix.
            // sendLatest() expires it at its original timestamp.
            continueNavigationStart(); sendLatest()
            return
        }
        sampleSequence &+= 1; lastLocation = loc; sentInvalid = false
        roadMatchPose = nil
        matchRoad(for: sample(loc), sequence: sampleSequence)
        lastMapAnchor = loc
        currentCoordinate = NavCoordinate(latitude: loc.coordinate.latitude, longitude: loc.coordinate.longitude)
        continueNavigationStart(); updateNavigation(loc); requestRerouteIfDue(); sendLatest()
    }
    private func matchRoad(for fix: MapLocationSample, sequence: UInt16) {
        guard canSendRoadMatch, roadMatchTask == nil, fix.accuracy <= 25,
              fix.speed.isFinite, (0...100).contains(fix.speed) else { return }
        let generation = session
        let budget = 0.065
        roadMatchWait = (sequence, ProcessInfo.processInfo.systemUptime + budget)
        // Published navigation state shares SwiftUI subscribers with location callbacks on main.
        roadMatchTask = Task { @MainActor [weak self] in
            let pose = await PhoneTileStore.shared.matchRoad(for: fix, sequence: sequence, session: generation)
            guard let self, !Task.isCancelled, self.session == generation else { return }
            self.roadMatchTask = nil
            self.roadMatchWait = nil
            if self.sampleSequence == sequence, self.lastLocation?.timestamp == fix.timestamp,
               self.sentTimestamp != fix.timestamp, let pose {
                self.roadMatchPose = (sequence, pose)
            }
            self.sendLatest()
        }
        DispatchQueue.main.asyncAfter(deadline: .now() + budget) { [weak self] in
            guard let self, self.session == generation, self.roadMatchWait?.sequence == sequence else { return }
            self.roadMatchWait = nil
            self.sendLatest()
        }
    }
    private func cancelNavigationWork() {
        navigationTaskID = UUID();navigationTask?.cancel();navigationTask = nil;navigationPlanning = false
        navigationStart.cancel(); navigationStarting = false
        turnWarmTask?.cancel();turnWarmTask = nil;turnWarmKey = nil
    }
    func selectNavigationDestination(_ value: NavDestination) {
        stopNavigation()
        destination = value
        navigationStatus = "目的地已选好，可以预览路线"
        if ready, sharing { previewRoutes() }
    }
    func previewRoutes() {
        guard !navigationActive, !navigationPlanning, !navigationStarting, destination != nil else { return }
        guard ready, sharing else {
            navigationStatus = "请先连接圆盘"; return
        }
        routeComparison = nil
        navigationStarting = true
        navigationStart.request(at: ProcessInfo.processInfo.systemUptime)
        continueNavigationStart()
    }
    private func continueNavigationStart() {
        let uptime = ProcessInfo.processInfo.systemUptime
        let usable = lastLocation.map { sample($0).usableForRoutePlanning(at: Date()) } ?? false
        switch navigationStart.advance(at: uptime, connected: ready, sharing: sharing,
                                       usableLocation: usable, requestAllowed: uptime-lastRouteRequest >= 5) {
        case .none: break
        case .wait: navigationStatus = usable ? "正在准备路线预览" : "取得定位后计算两条路线，可取消"
        case .expired:
            navigationStarting = false
            navigationStatus = "未获得可用定位，请到开阔处重试"
        case .plan:
            guard let loc = lastLocation, let destination else { navigationStarting = false; return }
            lastRouteRequest = uptime
            requestComparison(from: loc, to: destination)
        }
    }
    private func requestComparison(from loc: CLLocation, to destination: NavDestination) {
        let requestID = UUID()
        navigationTaskID = requestID
        navigationStarting = false
        navigationPlanning = true
        navigationStatus = "正在计算两条路线"
        let origin = NavCoordinate(latitude: loc.coordinate.latitude, longitude: loc.coordinate.longitude)
        navigationTask = Task { @MainActor [weak self] in
            guard let comparison = try? await NavRouteService.app.compare(from: origin, to: destination.coordinate),
                  let self, self.navigationTaskID == requestID, !Task.isCancelled else { return }
            self.navigationPlanning = false
            self.navigationTask = nil
            self.routeComparison = comparison
            self.navigationStatus = comparison.available.isEmpty ? "暂时没有可用路线" : "请选择一条路线"
        }
    }
    private func requestReroute(from loc: CLLocation, to destination: NavDestination, preference: NavRoutePreference) {
        let requestID = UUID()
        navigationTaskID = requestID
        navigationPlanning = true
        navigationStatus = "已偏离路线，正在按「\(preference.title)」重新规划"
        navigationLog.info("Reroute requested")
        let origin = NavCoordinate(latitude: loc.coordinate.latitude, longitude: loc.coordinate.longitude)
        navigationTask = Task { @MainActor [weak self] in
            do {
                let result = try await NavRouteService.app.route(from: origin, to: destination.coordinate, preference: preference)
                guard let self, self.navigationTaskID == requestID, !Task.isCancelled else { return }
                self.navigationPlanning = false; self.navigationTask = nil
                guard self.navigationActive, self.navigationGuidance.offRoute,
                      let latest = self.lastLocation, self.sharing else {
                    self.rerouteFailed(); return
                }
                let fix = self.sample(latest), now = Date()
                guard fix.valid(at: now), fix.accuracy <= 35 else { self.rerouteFailed(); return }
                let coordinate = NavCoordinate(latitude: fix.latitude, longitude: fix.longitude)
                let forwardLimit = min(1500, max(250, origin.distance(to: coordinate) * 2 + 100))
                var nextTracker = NavProgressTracker(deviationGraceUntil: now.addingTimeInterval(12))
                let guide = nextTracker.update(fix, route: result, now: now, initialForwardLimit: forwardLimit)
                guard !guide.paused else { self.rerouteFailed(waitingFrom: coordinate); return }
                self.rerouteRetry.replacementAccepted(at: ProcessInfo.processInfo.systemUptime, fix: fix)
                self.activateRoute(result, tracker: nextTracker, guidance: guide)
                self.navigationLog.info("Reroute accepted. Route ID: \(self.routeID, privacy: .public)")
            } catch {
                guard let self, self.navigationTaskID == requestID, !Task.isCancelled else { return }
                self.navigationPlanning = false; self.navigationTask = nil
                switch error as? NavFailure {
                case .noMotorwayFreeRoute?: self.rerouteFailed(waitingFrom: origin, avoidingMotorways: true)
                case .noSegment?, .noRoute?: self.rerouteFailed(waitingFrom: origin)
                default: self.rerouteFailed()
                }
            }
        }
    }
    private func rerouteFailed(waitingFrom origin: NavCoordinate? = nil, avoidingMotorways: Bool = false) {
        let uptime = ProcessInfo.processInfo.systemUptime
        if let origin {
            rerouteRetry.waitForMovement(from: origin, at: uptime)
            navigationStatus = avoidingMotorways ? "暂未找到避开高速的路线，移动后会再规划" : "当前位置尚未接上可导航路线，移动后会再规划"
            navigationLog.notice("Reroute cannot connect to the current road. Waiting for movement.")
            lastGuideUptime = -.infinity
        } else {
            rerouteRetry.failed(at: uptime)
            navigationStatus = "暂未找到新路线，将自动重试"
            navigationLog.notice("Reroute unavailable. Waiting to retry.")
        }
    }
    func selectPreviewRoute(_ preference: NavRoutePreference) {
        routeComparison?.select(preference)
    }
    func startSelectedRoute() {
        guard !navigationActive, !navigationPlanning, !navigationStarting,
              ready, sharing, let comparison = routeComparison, comparison.selection != nil else { return }
        let now = Date()
        guard let loc = lastLocation, sample(loc).usableForRoutePlanning(at: now) else {
            navigationStatus = "定位暂不可用，请等定位恢复后再开始"; return
        }
        let position = NavCoordinate(latitude: loc.coordinate.latitude, longitude: loc.coordinate.longitude)
        guard let chosen = comparison.chosenRoute(near: position) else {
            routeComparison = nil
            navigationStatus = "当前位置已变化，请重新规划"; return
        }
        activeRoutePreference = chosen.preference
        routeComparison = nil
        rerouteRetry = NavRerouteRetry()
        var nextTracker = NavProgressTracker(waitForInitialRoad: true)
        let guide = nextTracker.update(sample(loc), route: chosen.route, now: now)
        activateRoute(chosen.route, tracker: nextTracker, guidance: guide)
    }
    private func activateRoute(_ route: NavRoute, tracker: NavProgressTracker, guidance: NavGuidance) {
        setDemoMode(.stopped)
        turnWarmTask?.cancel();turnWarmTask = nil;turnWarmKey = nil
        routeID &+= 1
        if routeID == 0 { routeID = 1 }
        plannedRoute = route; navigationActive = true; self.tracker = tracker
        guideSequence = 0; navigationGuidance = guidance
        queueRoute(route)
        navigationStatus = guidance.waitingToJoin ? "等待驶入路线，靠近紫线后开始指引" : "正在同步路线到圆盘"
        sendLatest()
    }
    private func queueRoute(_ route: NavRoute) {
        var frames = NavWire.upload(route, id: routeID, surfaceOnly: activeRoutePreference == .avoidMotorways)
        if navigationProtocol == nil {
            frames.insert(contentsOf: [NavWire.frame(0, route: 4), NavWire.frame(0, route: 3), NavWire.frame(0, route: 2)], at: 0)
        }
        transfer.replace(frames); navigationUploadProgress = 0; lastGuideUptime = -.infinity
    }
    func stopNavigation() {
        cancelNavigationWork()
        let shouldClear = navigationActive || transfer.next != nil
        navigationActive = false;navigationGuidance = NavGuidance();navigationUploadProgress = 1
        routeComparison = nil;activeRoutePreference = nil;plannedRoute = nil
        if shouldClear { transfer.replace([NavWire.frame(5)]);sendLatest() }
        navigationStatus = "导航已结束，定位分享继续"
    }
    private func updateNavigation(_ loc: CLLocation) {
        guard navigationActive, let route = plannedRoute else { return }
        let previous = navigationGuidance
        navigationGuidance = tracker.update(sample(loc), route: route, now: Date())
        warmPostTurnMap(route: route, guidance: navigationGuidance)
        if previous.offRoute != navigationGuidance.offRoute ||
            previous.paused != navigationGuidance.paused || previous.arrived != navigationGuidance.arrived {
            lastGuideUptime = -.infinity
        }
        guard !navigationGuidance.paused, !navigationGuidance.offRoute else {
            rerouteRetry.uncertain()
            if navigationGuidance.offRoute && !previous.offRoute && !navigationPlanning {
                navigationStatus = "已偏离路线，正在确认位置"
            }
            return
        }
        if navigationPlanning { cancelNavigationWork() }
        rerouteRetry.matched(at: ProcessInfo.processInfo.systemUptime)
        if navigationGuidance.arrived { navigationStatus = "已到达目的地" }
        else if ready && !transfer.failed && transfer.next == nil { navigationStatus = "导航中" }
    }
    private func warmPostTurnMap(route: NavRoute, guidance: NavGuidance) {
        guard phoneMapEnabled, rasterV2Enabled, !roundMapPageClosed, mapStyle != .greenRadar,
              let point = route.postTurnMapPoint(for: guidance) else { return }
        let key = "\(routeID)-\(guidance.maneuverID)-\(mapStyle.rawValue)"
        guard key != turnWarmKey else { return }
        turnWarmTask?.cancel();turnWarmKey = key
        let style = mapStyle.rawValue, online = !offlineMapsOnly
        let surfaceOnly = activeRoutePreference == .avoidMotorways
        turnWarmTask = Task { @MainActor in
            do {
                let plan = try await PhoneTileStore.shared.plan(at: point, width: 150, theme: style,
                    course: -1, speed: 0, route: route.displayPoints, online: online, surfaceOnly: surfaceOnly)
                try Task.checkCancellation()
                await PhoneTileStore.shared.warm(plan.required, source: plan.source, online: online)
            } catch { /* Ordinary map demand retries if the ahead cache is unavailable. */ }
        }
    }
    private func requestRerouteIfDue() {
        guard sharing, navigationActive, !navigationPlanning, let preference = activeRoutePreference,
              let destination, let loc = lastLocation else { return }
        let fix = sample(loc)
        guard fix.valid(at: Date()), rerouteRetry.startIfDue(at: ProcessInfo.processInfo.systemUptime,
                                                            guidance: navigationGuidance, fix: fix) else { return }
        // Planning depends on the phone's GPS and network. A pending upload
        // or a temporary BLE disconnect must not block a new route.
        requestReroute(from: loc, to: destination, preference: preference)
    }
    private func sample(_ loc: CLLocation) -> MapLocationSample {
        MapLocationSample(latitude: loc.coordinate.latitude, longitude: loc.coordinate.longitude,
                          course: loc.course, speed: loc.speed, accuracy: loc.horizontalAccuracy, timestamp: loc.timestamp)
    }
    func setPhoneMapPrototype(_ enabled: Bool) {
        UserDefaults.standard.set(enabled,forKey: "phonePreparedMapEnabled")
        tileWarmTask?.cancel();tileSlots = [:];inventoryNext = nil;inventoryRead = false;rasterV2Enabled = false
        phoneMapEnabled = enabled;rasterToken = UUID();rasterTask?.cancel();rasterTask = nil
        rasterUpload = nil;rasterImage = nil;rasterDemand = nil;rasterRetry = -.infinity;rasterPoll = -.infinity
        rasterCredits = rasterBurst;rasterUnconfirmed = false
        phoneMapStatus = enabled ? "地图由手机生成" : "使用圆盘 Wi-Fi 地图"
        if enabled && ready && rasterCharacteristic == nil { phoneMapStatus = "未发现新增地图服务，正在重新检查圆盘";peripheral?.discoverServices([service]) }
        rasterDiagnostic("toggle")
        sendLatest()
    }
    private func resetRasterSession() {
        roadMatchTask?.cancel();roadMatchTask = nil;roadMatchWait = nil
        roadMatchPose = nil;roadMatchRejected = false
        styleControl.resetConnection(); styleWriteValue = nil; mapStyleStatus = "连接圆盘后同步"
        demoControl.resetConnection();demoMode = .stopped;demoStatus = "连接圆盘后可模拟行驶"
        roundMapPageClosed = false
        rasterToken = UUID();rasterTask?.cancel();rasterTask = nil;rasterUpload = nil;rasterImage = nil
        rasterDemand = nil;rasterCharacteristic = nil;rasterOperation = nil;rasterRemoteEnabled = false;rasterKnown = false;rasterPoll = -.infinity
        rasterCredits = rasterBurst;rasterUnconfirmed = false;rasterProbed = false;rasterCapabilities = 0;rasterPreviewGeneration = nil;rasterPreviewImage = nil;rasterV2Enabled = false;tileSlots = [:];inventoryNext = nil;inventoryRead = false;tileWarmTask?.cancel()
    }
    private func failRaster() {
        let wasV2 = rasterDemand?.version == 2 || rasterV2Enabled
        rasterToken = UUID();rasterTask?.cancel();rasterTask = nil;rasterUpload = nil;rasterImage = nil;rasterDemand = nil
        rasterPoll = -.infinity;rasterRetry = ProcessInfo.processInfo.systemUptime + 3
        rasterCredits = rasterBurst;rasterUnconfirmed = false
        phoneMapStatus = "底图同步暂未完成，将重试；定位与导航继续"
        if wasV2 { inventoryNext = 0;tileSlots = [:] };inventoryRead = false
        rasterDiagnostic("retry")
    }
    private func acceptRasterDemand(_ demand: PhoneMapDemand) {
        let previousGeneration = rasterDemand?.generation
        let firstV2 = rasterDemand?.version != 2 && demand.version == 2
        if demand.state == 0 {
            rasterCapabilities = demand.capabilities
            if roundMapPageClosed != demand.mapPageClosed { roundMapPageClosed = demand.mapPageClosed }
            styleControl.observe(theme: demand.theme, capabilities: demand.capabilities)
            demoControl.observe(capabilities: demand.capabilities)
            demoMode = demoControl.confirmed;updateDemoStatus()
            if let desired = styleControl.desired { mapStyle = desired; UserDefaults.standard.set(Int(desired.rawValue), forKey: "phoneMapStyle") }
            updateMapStyleStatus()
        }
        rasterRemoteEnabled = demand.enabled;rasterKnown = true
        rasterDemand = demand;rasterDiagnostic("status")
        if roundMapPageClosed {
            if previousGeneration != demand.generation {
                cancelRasterPlan()
                inventoryNext = nil; inventoryRead = false
                turnWarmTask?.cancel(); turnWarmTask = nil; turnWarmKey = nil
            }
            if phoneMapStatus != "打开圆盘地图后同步" { phoneMapStatus = "打开圆盘地图后同步" }
            return
        }
        if styleControl.pending { cancelRasterPlan(); return }
        if demand.demoActive {
            cancelRasterPlan();inventoryNext = nil;inventoryRead = false
            phoneMapStatus = "圆盘正在模拟行驶"
            return
        }
        guard phoneMapEnabled, demand.enabled else { return }
        if demand.localRadar {
            cancelRasterPlan();inventoryNext = nil;inventoryRead = false
            phoneMapStatus = "绿色雷达 · 圆盘本地显示，无需传图"
            return
        }
        if let previousGeneration, previousGeneration != demand.generation {
            rasterToken = UUID();rasterTask?.cancel();rasterTask = nil;rasterUpload = nil;rasterImage = nil
            rasterCredits = rasterBurst;rasterUnconfirmed = false
        }
        rasterDemand = demand
        if demand.version == 2 && (firstV2 || previousGeneration != demand.generation) { inventoryNext = 0;inventoryRead = false;tileSlots = [:];tileWarmTask?.cancel() }
        if demand.emptyTileInventory { inventoryNext = nil;inventoryRead = false;tileSlots = [:] }
        if rasterUnconfirmed, var upload = rasterUpload, !upload.committed {
            if Int(demand.received)<upload.offset { rasterBurstLimit=max(4,rasterBurstLimit/2);rasterRewinds+=1 }
            guard demand.state == 1, demand.id == upload.image.id, demand.length == upload.image.bytes.count,
                  upload.confirm(received: Int(demand.received)) else { failRaster();return }
            rasterUpload = upload;rasterCredits = rasterBurst;rasterUnconfirmed = false
        }
        if let upload = rasterUpload, upload.committed, demand.state == 0, demand.id == upload.image.id {
            rasterImage = upload.image;rasterUpload = nil
            if upload.image.preview { rasterPreviewGeneration = demand.generation;rasterPreviewImage = upload.image }
            if let key = upload.image.tile {
                guard let slot = demand.cacheSlot else { failRaster();return }
                tileSlots[slot] = key
            }
            let elapsed = Int((ProcessInfo.processInfo.systemUptime-rasterStarted)*1000)
            rasterTransferSeconds = min(3, max(0.5, Double(elapsed)/1000))
            phoneMapStatus = upload.image.preview ? "完整预览已显示 · 正在补充细节" : "底图 \(upload.image.bytes.count/1024) KB · 手机生成 \(upload.image.prepareMs) ms · 传图及解码 \(elapsed) ms"
            NSLog("PhoneMap complete width=%d theme=%d bytes=%d prepare_ms=%d transfer_decode_ms=%d", upload.image.width, upload.image.theme, upload.image.bytes.count, upload.image.prepareMs, elapsed)
        } else if demand.state == 4 && (rasterUpload?.phase ?? 0) > 0 { failRaster();return }
        guard rasterUpload == nil, rasterTask == nil, ProcessInfo.processInfo.systemUptime >= rasterRetry,
              let loc = demand.version == 2 ? lastMapAnchor : lastLocation,
              demand.version == 2 ? sample(loc).usableForBasemap(at: Date()) : sample(loc).valid(at: Date()) else { return }
        if demand.version == 2 {
            let point=rasterPoint(demand,location:loc)
            let needsPreview=demand.capabilities&1 != 0 && demand.capabilities&12 == 0 && (rasterPreviewGeneration != demand.generation || rasterPreviewImage?.covers(point) != true)
            guard (inventoryNext == nil || needsPreview), rasterV2Enabled, demand.state == 0 else { return }
            prepareTile(demand, location: loc);return
        }
        if offlineMapsOnly { phoneMapStatus = "离线分块地图需要更新圆盘固件";return }
        let coordinate = NavCoordinate(latitude: loc.coordinate.latitude, longitude: loc.coordinate.longitude)
        let headingValid = loc.course.isFinite && loc.course >= 0 && loc.course < 360
        let speed = loc.speed.isFinite && loc.speed >= 0 && loc.speed <= 100 ? loc.speed : 0
        let heading = headingValid ? loc.course : 0
        let course = heading * .pi / 180
        let predict = headingValid && speed > 2 ? min(speed*(rasterTransferSeconds+0.4), Double(demand.width)*65/466) : 0
        var futureLon = coordinate.longitude + sin(course)*predict/(111_320*cos(coordinate.latitude * .pi/180))
        if futureLon > 180 { futureLon -= 360 };if futureLon < -180 { futureLon += 360 }
        let future = NavCoordinate(latitude: coordinate.latitude + cos(course)*predict/111_320, longitude: futureLon)
        if let image = rasterImage, image.generation == demand.generation, image.covers(future) { return }
        // Bias a new block forward within the bitmap's 87-pixel margin.
        let ahead = headingValid && speed > 2 ? min(speed*1.5, Double(demand.width)*40/466) : 0
        let radians = heading * .pi / 180
        let lat = coordinate.latitude + cos(radians)*ahead/111_320
        var lon = coordinate.longitude + sin(radians)*ahead/(111_320*cos(coordinate.latitude * .pi/180))
        if lon > 180 { lon -= 360 };if lon < -180 { lon += 360 }
        let center = NavCoordinate(latitude: lat, longitude: lon)
        let token = UUID();rasterToken = token
        phoneMapStatus = "手机正在准备 \(demand.width) 米底图；圆盘无需 Wi-Fi"
        rasterDiagnostic("prepare-start")
        rasterTask = Task { @MainActor [weak self] in
            do {
                var image = try await PhoneMapStore.shared.prepare(demand, center: center)
                guard let self, self.rasterToken == token, self.phoneMapEnabled, self.ready, !Task.isCancelled else { return }
                self.rasterTask = nil;self.rasterSequence &+= 1;if self.rasterSequence == 0 { self.rasterSequence = 1 }
                image.id = self.rasterSequence;self.rasterUpload = PhoneMapUpload(image: image)
                self.rasterCredits = rasterBurst;self.rasterUnconfirmed = false
                self.rasterStarted = ProcessInfo.processInfo.systemUptime;self.phoneMapStatus = "底图已生成，正在通过蓝牙同步"
                self.rasterDiagnostic("prepare-ready")
                self.sendLatest()
            } catch {
                guard let self, self.rasterToken == token, !Task.isCancelled else { return }
                self.rasterTask = nil;self.rasterRetry = ProcessInfo.processInfo.systemUptime + 10
                self.phoneMapStatus = "底图准备失败；首次需要手机联网，已缓存区域可离线使用"
                self.rasterDiagnosticError = "prepare: \((error as NSError).domain) \((error as NSError).code)";self.rasterDiagnostic("prepare-error")
            }
        }
    }
    private func cancelRasterPlan() {
        rasterToken = UUID();rasterTask?.cancel();rasterTask = nil;tileWarmTask?.cancel();tileWarmTask = nil
        rasterUpload = nil;rasterUnconfirmed = false;rasterCredits = rasterBurst
    }
    private func rasterPoint(_ demand:PhoneMapDemand,location loc:CLLocation)->NavCoordinate {
        let anchor = NavCoordinate(latitude: loc.coordinate.latitude, longitude: loc.coordinate.longitude)
        let requested = NavCoordinate(latitude: Double(demand.latitudeE7)/1e7,longitude: Double(demand.longitudeE7)/1e7)
        // Match the receiver's smoothed camera so prefetch cannot repeatedly
        // evict blocks that the receiver still protects as its current view.
        return requested.valid && requested.distance(to: anchor) < 100 ? requested:anchor
    }
    private func prepareTile(_ demand: PhoneMapDemand, location loc: CLLocation) {
        let point=rasterPoint(demand,location:loc)
        let route = navigationActive ? (plannedRoute?.displayPoints ?? []) : []
        let online = !offlineMapsOnly, token = UUID();rasterToken = token
        let existing = Set(tileSlots.values)
        rasterTask = Task { @MainActor [weak self] in
            do {
                let plan = try await PhoneTileStore.shared.plan(at: point,width: demand.width,theme: demand.theme,course: loc.course,speed: loc.speed,route: route,online: online,surfaceOnly: demand.surfaceOnly)
                guard let self, self.rasterToken == token, !Task.isCancelled else { return }
                guard let key = plan.ordered.first(where: { !existing.contains($0) }) else {
                    self.rasterTask = nil;self.phoneMapStatus = "地图块已缓存 · 当前位置及前方已就绪";return
                }
                let needsPreview = self.rasterPreviewGeneration != demand.generation || self.rasterPreviewImage?.covers(point) != true
                let preview = demand.capabilities&1 != 0 && demand.capabilities&12 == 0 && needsPreview
                var image: PhoneMapImage
                if preview { image = try await PhoneTileStore.shared.preview(at: point,width:demand.width,theme:demand.theme,source:plan.source,online:online,generation:demand.generation,surfaceOnly:demand.surfaceOnly) }
                else { image = try await PhoneTileStore.shared.prepare(key,source: plan.source,online: online,generation: demand.generation) }
                guard self.rasterToken == token, self.phoneMapEnabled, self.ready, !Task.isCancelled else { return }
                self.rasterTask = nil;self.rasterSequence &+= 1;if self.rasterSequence == 0 { self.rasterSequence = 1 }
                image.id = self.rasterSequence;self.rasterUpload = PhoneMapUpload(image: image)
                self.rasterCredits = rasterBurst;self.rasterUnconfirmed = false;self.rasterStarted = ProcessInfo.processInfo.systemUptime
                self.phoneMapStatus = image.preview ? "正在同步完整地图预览" : "蓝牙补充地图块 · 已缓存 \(existing.count)/16 块"
                self.tileWarmTask?.cancel()
                self.tileWarmTask = Task { await PhoneTileStore.shared.warm(Array(plan.ordered.filter { $0 != key && !existing.contains($0) }.prefix(4)),source: plan.source,online: online) }
                self.sendLatest()
            } catch {
                guard let self, self.rasterToken == token, !Task.isCancelled else { return }
                self.rasterTask = nil;self.rasterRetry = ProcessInfo.processInfo.systemUptime+5
                self.rasterDiagnosticError = "tile: \(error.localizedDescription)"
                self.phoneMapStatus = (error as? LocalizedError)?.errorDescription ?? "地图块暂不可用，将重试；定位继续"
                self.rasterDiagnostic("tile-prepare-error")
            }
        }
    }
    func peripheralIsReady(toSendWriteWithoutResponse peripheral: CBPeripheral) {
        if self.peripheral === peripheral { sendLatest() }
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
    private func sendLatest() {
        writeLocationHealth()
        guard ready, !recovering else { return }
        let uptime = ProcessInfo.processInfo.systemUptime
        if waitingForWrite {
            if window.expired(at: uptime) { recoverWrite() }
            return
        }
        guard let peripheral, let characteristic else { return }
        var targetCharacteristic = characteristic
        var readingRaster = false
        var frame: Data?
        inFlightNavigation = nil;rasterOperation = nil
        let delay = 0.5 - (uptime - lastSentUptime)
        if let rasterCharacteristic, uptime >= nextClockSyncUptime {
            targetCharacteristic = rasterCharacteristic
            frame = clockSyncPacket()
            rasterOperation = 14
            nextClockSyncUptime = uptime + 60
        }
        if frame == nil, sharing && delay <= 0 {
            if let loc = lastLocation, sample(loc).valid(at: Date()) {
                let roadPending = canSendRoadMatch && roadMatchWait?.sequence == sampleSequence &&
                    uptime < (roadMatchWait?.deadline ?? 0)
                if !roadPending && (packetVersion != 1 || sentTimestamp != loc.timestamp),
                   let gps = sample(loc).packet(version: packetVersion, sequence: sampleSequence, at: Date()) {
                    frame = gps
                    if packetVersion == 2, canSendRoadMatch, let rasterCharacteristic,
                       let pose = roadMatchPose, pose.sequence == sampleSequence,
                       sentTimestamp != loc.timestamp {
                        targetCharacteristic = rasterCharacteristic
                        frame = Data([82, 11]) + gps + pose.bytes
                        rasterOperation = 12
                        roadMatchPose = nil
                    }
                    sentTimestamp = loc.timestamp
                    status = "定位分享中 · 精度约 \(Int(loc.horizontalAccuracy.rounded())) 米"
                }
            } else if packetVersion == 2 && !sentInvalid {
                frame = MapLocationSample.invalidPacket(sequence: sampleSequence);sentInvalid = true
                status = "等待新 GPS · 保留上次位置"
            }
            if frame != nil { lastSentUptime = uptime }
        }
        if frame == nil, fuelReadPending, let rasterCharacteristic {
            targetCharacteristic = rasterCharacteristic
            readingRaster = true
            rasterOperation = 11
        } else if frame == nil, fuelReadRequested {
            fuelReadRequested = false
            if let rasterCharacteristic {
                targetCharacteristic = rasterCharacteristic
                frame = Data([82, 10])
                rasterOperation = 10
            } else { fuelReadStatus = "圆盘固件尚不支持读取油量" }
        }
        if frame == nil, !readingRaster, let desiredFuelPacket, desiredFuelPacket != sentFuelPacket,
           desiredFuelPacket != failedFuelPacket {
            if let rasterCharacteristic {
                targetCharacteristic = rasterCharacteristic
                frame = desiredFuelPacket
                inFlightFuelPacket = desiredFuelPacket
                rasterOperation = 9
            } else {
                failedFuelPacket = desiredFuelPacket
                fuelSyncStatus = "圆盘固件尚不支持油量同步"
            }
        }
        if !sharing && frame == nil { return }
        if frame == nil, !roundMapPageClosed, let rasterCharacteristic, demoControl.pending {
            targetCharacteristic = rasterCharacteristic
            if !rasterKnown || uptime-rasterPoll >= 0.15 {
                rasterPoll = uptime;readingRaster = true;rasterOperation = 4
            } else if let command = demoControl.next(at: uptime) {
                frame = command;rasterOperation = 13
            }
        }
        // One small mode command/readback goes ahead of route/tile bulk work;
        // the live GPS packet above retains first priority.
        if frame == nil, !roundMapPageClosed, let rasterCharacteristic, styleControl.pending {
            if !rasterKnown {
                targetCharacteristic = rasterCharacteristic
                rasterPoll = uptime; readingRaster = true; rasterOperation = 4
            } else if let command = styleControl.next(at: uptime) {
                targetCharacteristic = rasterCharacteristic
                frame = command; rasterOperation = 8; styleWriteValue = styleControl.desired
            } else if uptime-rasterPoll >= 0.15 {
                targetCharacteristic = rasterCharacteristic
                rasterPoll = uptime; readingRaster = true; rasterOperation = 4
            }
            updateMapStyleStatus()
        }
        if frame == nil, !readingRaster, let pending = transfer.next {
            frame = pending
            inFlightNavigation = (transfer.generation, pending[1], pending[1] == 0 ? pending[2] : 0)
        }
        let guideVersion = navigationProtocol ?? 1
        let guideInterval = guideVersion >= 2 && lastGuidedSample != sampleSequence ? 0.4 : 1.0
        if frame == nil, !readingRaster, navigationActive, !transfer.failed, uptime - lastGuideUptime >= guideInterval {
            var guide = navigationGuidance
            if let loc = lastLocation, sample(loc).valid(at: Date()) {
                if guide.offRoute && rerouteRetry.waitingForMovement(at: sample(loc)) { guide.paused = true }
            } else {
                guide.paused = true
            }
            guideSequence &+= 1
            let message = NavWire.guidance(guide, id: routeID, sequence: guideSequence, version: guideVersion)
            frame = message
            inFlightNavigation = (transfer.generation, message[1], 0)
            lastGuideUptime = uptime; lastGuidedSample = sampleSequence
        }
        if frame == nil, !readingRaster, let rasterCharacteristic, uptime >= rasterRetry {
            targetCharacteristic = rasterCharacteristic
            if !rasterProbed {
                rasterOperation = 7;frame = Data([82,7])
            } else if !rasterKnown {
                rasterPoll = uptime;readingRaster = true;rasterOperation = 4
            } else if roundMapPageClosed {
                if uptime-rasterPoll >= 2 { rasterPoll = uptime;readingRaster = true;rasterOperation = 4 }
            } else if !styleControl.pending && (phoneMapEnabled != rasterRemoteEnabled || (phoneMapEnabled && rasterDemand?.version == 2 && !rasterV2Enabled)) {
                rasterCommandEnabled = phoneMapEnabled;rasterOperation = 0;frame = Data([82, 0, phoneMapEnabled ? 1 : 0]);if rasterDemand?.version == 2 { frame?.append(2) }
            } else if phoneMapEnabled, !styleControl.pending, let index = inventoryNext, rasterUpload == nil || inventoryRead {
                if !inventoryRead && rasterDemand?.state != 0 { rasterPoll = uptime;readingRaster = true;rasterOperation = 4 }
                else if inventoryRead { readingRaster = true;rasterOperation = 4 }
                else { frame = Data([82,6,UInt8(index)]);rasterOperation = 6 }
            } else if phoneMapEnabled && !styleControl.pending {
                let interval: TimeInterval = rasterUpload?.committed == true || (rasterDemand?.state ?? 0) >= 2 ? 0.1 : 1
                if uptime-rasterPoll >= interval || (rasterUnconfirmed && (rasterCredits == 0 || rasterUpload?.phase == 2)) {
                    rasterPoll = uptime;readingRaster = true;rasterOperation = 4
                } else if var upload = rasterUpload, let next = upload.next(maximum: min(512, peripheral.maximumWriteValueLength(for: .withResponse), peripheral.maximumWriteValueLength(for: .withoutResponse))) {
                    frame = next;rasterOperation = next[1];rasterUpload = upload
                }
            }
        }
        guard frame != nil || readingRaster else {
            scheduledSend?.cancel();let generation = session
            let task = DispatchWorkItem { [weak self] in
                guard let self, self.session == generation else { return };self.sendLatest()
            }
            scheduledSend = task;DispatchQueue.main.asyncAfter(deadline: .now() + max(0.1, delay > 0 ? delay : 0.5), execute: task);return
        }
        if let frame, frame.count > peripheral.maximumWriteValueLength(for: .withResponse) { inFlightNavigation = nil;rasterOperation = nil;return }
        if let frame, rasterOperation == 2, targetCharacteristic.properties.contains(.writeWithoutResponse) {
            guard peripheral.canSendWriteWithoutResponse else { return }
            // A negotiated bounded burst, then read back the actual byte offset.
            // GPS/guidance gets another scheduling opportunity between chunks.
            peripheral.writeValue(frame, for: targetCharacteristic, type: .withoutResponse)
            rasterUpload?.acknowledge();rasterCredits -= 1;rasterUnconfirmed = true;rasterOperation = nil
            DispatchQueue.main.async { [weak self] in self?.sendLatest() };return
        }
        rasterFlightID = rasterUpload?.image.id
        waitingForWrite = true
        let ticket = window.begin(at: uptime), generation = session
        let task = DispatchWorkItem { [weak self] in
            guard let self, self.session == generation,
                  self.window.expired(at: ProcessInfo.processInfo.systemUptime, ticket: ticket) else { return }
            self.recoverWrite()
        }
        writeTimeout?.cancel(); writeTimeout = task
        DispatchQueue.main.asyncAfter(deadline: .now() + 6.05, execute: task)
        if readingRaster { peripheral.readValue(for: targetCharacteristic) }
        else if let frame { peripheral.writeValue(frame, for: targetCharacteristic, type: .withResponse) }
    }
}
