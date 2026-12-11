import SwiftUI

enum MonitorModule: String, CaseIterable, Identifiable {
    case speedometer, engine, vehicle, fuel, faultCodes
    var id: String { rawValue }
    var title: String {
        switch self {
        case .speedometer: return "速度仪表"
        case .engine: return "发动机监控"
        case .vehicle: return "车辆概览"
        case .fuel: return "燃油"
        case .faultCodes: return "故障码"
        }
    }
    var subtitle: String {
        switch self {
        case .speedometer: return "经典、座舱、运动与复古"
        case .engine: return "转速、水温、油温与进气状态"
        case .vehicle: return "车外温度与电压"
        case .fuel: return "当前油量与加油记录"
        case .faultCodes: return "已确认、待定与永久码"
        }
    }
    var symbol: String {
        switch self {
        case .speedometer: return "speedometer"
        case .engine: return "engine.combustion"
        case .vehicle: return "car.side"
        case .fuel: return "fuelpump"
        case .faultCodes: return "exclamationmark.triangle"
        }
    }
    var focus: PollingFocus {
        switch self {
        case .speedometer: return InstrumentStyle.saved == .retro ? .retro : .speedometer
        case .engine: return .engine
        case .vehicle, .fuel: return .vehicle
        case .faultCodes: return .home
        }
    }
}

struct AppRootView: View {
    let connection: OBDConnection
    @StateObject private var round = RoundCompanion()
    @State private var showingOBD = false
    @State private var showingRound = false
    @State private var initialInstrument: MonitorModule?

    init(connection: OBDConnection) {
        self.connection = connection
        #if DEBUG
        let arguments = ProcessInfo.processInfo.arguments
        if arguments.contains("--round") { _showingRound = State(initialValue: true) }
        if let index = arguments.firstIndex(of: "--module"), index + 1 < arguments.count,
           let instrument = MonitorModule(rawValue: arguments[index + 1]) {
            _initialInstrument = State(initialValue: instrument)
            _showingOBD = State(initialValue: true)
        } else if arguments.contains("--obd") || arguments.contains("--demo") {
            _showingOBD = State(initialValue: true)
        }
        #endif
    }

    var body: some View {
        Group {
            if showingOBD {
                PhoneOBDModuleView(connection: connection, round: round, initialInstrument: initialInstrument,
                                   openRound: openRound, close: closeOBD)
            } else {
                HomeView(openOBD: { showingOBD = true }, openRound: openRound)
            }
        }
        // Present above the OBD flow so a round fuel reading can return to the same refuel form.
        .fullScreenCover(isPresented: $showingRound, onDismiss: { round.stop() }) {
            RoundModuleView(model: round)
        }
        .onReceive(connection.$fuelGarage) { garage in round.setFuelPacket(garage.roundDisplayPacket) }
        .onAppear {
            round.fuelLogCursor = { [connection] in connection.fuelGarage.displayRunCursor ?? 1 }
            round.onFuelLogPage = { [connection] page in connection.ingestFuelLog(page) }
        }
    }

    private func openRound() {
        if showingOBD { connection.disconnect() }
        showingRound = true
    }

    private func closeOBD() {
        connection.disconnect()
        connection.setPollingFocus(.home)
        initialInstrument = nil
        showingOBD = false
    }
}

private struct PhoneOBDModuleView: View {
    @ObservedObject var connection: OBDConnection
    let round: RoundCompanion
    let openRound: () -> Void
    let close: () -> Void
    @State private var instrument: MonitorModule?
    @State private var showDevices = false
    @State private var selectedDevice = false
    @State private var showDemoSettings = false

    init(connection: OBDConnection, round: RoundCompanion, initialInstrument: MonitorModule?,
         openRound: @escaping () -> Void, close: @escaping () -> Void) {
        self.connection = connection
        self.round = round
        self.openRound = openRound
        self.close = close
        _instrument = State(initialValue: initialInstrument)
    }

    var body: some View {
        Group {
            switch instrument {
            case .speedometer:
                DashboardView(connection: connection, openConnection: beginConnection, goHome: returnToOBD)
            case .fuel:
                FuelView(connection: connection, round: round,
                         connect: beginConnection, openMap: openRound, goHome: returnToOBD)
            case .faultCodes:
                FaultCodesView(connection: connection, connect: beginConnection, goHome: returnToOBD)
            case .engine, .vehicle:
                if let instrument {
                    MetricModuleView(connection: connection, module: instrument,
                                     connect: beginConnection, goHome: returnToOBD)
                }
            case nil:
                PhoneOBDHomeView(connection: connection, openModule: { instrument = $0 },
                                 connect: beginConnection, showDemoSettings: beginDemo, close: close)
            }
        }
        .onAppear { updateInstrument() }
        .onChange(of: instrument) { _, _ in updateInstrument() }
        .sheet(isPresented: $showDevices, onDismiss: {
            if !selectedDevice { connection.disconnect() }
        }) {
            ConnectionPickerView(connection: connection) { id in
                selectedDevice = true
                connection.connect(id)
                showDevices = false
            }
        }
        .sheet(isPresented: $showDemoSettings) {
            DemoSettingsView(connection: connection) {
                showDemoSettings = false
                instrument = .speedometer
            }
        }
    }

    private func beginConnection() {
        selectedDevice = false
        showDevices = true
        connection.scan()
    }
    private func returnToOBD() { instrument = nil }
    private func beginDemo() {
        if connection.isDemo { showDemoSettings = true }
        else { connection.startDemo(); instrument = .speedometer }
    }
    private func updateInstrument() {
        connection.setPollingFocus(instrument?.focus ?? .home)
        if instrument != .speedometer { InstrumentOrientation.apply(nil) }
    }
}

struct ConnectionPickerView: View {
    @ObservedObject var connection: OBDConnection
    let select: (UUID) -> Void
    @Environment(\.dismiss) private var dismiss

    var body: some View {
        NavigationStack {
            List {
                Section {
                    ForEach(connection.devices) { device in
                        Button { select(device.id) } label: {
                            HStack(spacing: 12) {
                                Image(systemName: "antenna.radiowaves.left.and.right").foregroundStyle(.mint)
                                VStack(alignment: .leading, spacing: 4) {
                                    Text(device.name).foregroundStyle(.primary)
                                    Text(device.lastUsed ? "上次使用的设备" : String(device.id.uuidString.suffix(6)))
                                        .font(.caption).foregroundStyle(.secondary)
                                }
                                Spacer()
                                Image(systemName: "chevron.right").foregroundStyle(.secondary)
                            }.padding(.vertical, 6)
                        }
                    }
                    if connection.devices.isEmpty {
                        VStack(alignment: .leading, spacing: 8) {
                            Text(connection.status).font(.headline)
                            Text(connection.detail).font(.footnote).foregroundStyle(.secondary)
                        }.padding(.vertical, 12)
                    }
                } footer: {
                    Text("保持车辆通电，并断开其他 App 的 CX 连接。")
                }
                Button("重新扫描") { connection.scan() }
            }
            .navigationTitle("连接车辆")
            .navigationBarTitleDisplayMode(.inline)
            .toolbar { ToolbarItem(placement: .cancellationAction) { Button("取消") { dismiss() } } }
        }
        .preferredColorScheme(.dark)
        .tint(.mint)
    }
}

struct DemoSettingsView: View {
    @ObservedObject var connection: OBDConnection
    var showInstrument: (() -> Void)? = nil
    @Environment(\.dismiss) private var dismiss
    @State private var fixedSpeed = 80.0

    var body: some View {
        NavigationStack {
            Form {
                Section {
                    Label(connection.isDemo ? "演示已开启" : "演示未开启", systemImage: "play.circle")
                    Text("模拟数据，仅用于预览。")
                        .font(.footnote).foregroundStyle(.secondary)
                    Button("自动演示") { connection.startDemo(); openInstrument() }
                }
                Section {
                    HStack {
                        ForEach([30, 60, 100], id: \.self) { value in
                            Button("\(value) km/h") { setSpeed(value); openInstrument() }
                                .buttonStyle(.bordered).frame(maxWidth: .infinity)
                        }
                    }
                    HStack { Text("车速"); Spacer(); Text("\(Int(fixedSpeed)) km/h").monospacedDigit() }
                    Slider(value: $fixedSpeed, in: 0...200, step: 1) { editing in
                        if !editing { setSpeed(Int(fixedSpeed)) }
                    }
                    Button("查看仪表") { setSpeed(Int(fixedSpeed)); openInstrument() }
                } header: {
                    Text("固定演示速度")
                }
                if connection.isDemo {
                    Section { Button("结束演示", role: .destructive) { connection.disconnect() } }
                }
            }
            .navigationTitle("演示设置")
            .navigationBarTitleDisplayMode(.inline)
            .toolbar { ToolbarItem(placement: .confirmationAction) { Button("完成") { dismiss() } } }
        }
        .preferredColorScheme(.dark)
        .tint(.mint)
        .onAppear { fixedSpeed = Double(connection.demoFixedSpeed ?? 80) }
    }
    private func setSpeed(_ value: Int) {
        fixedSpeed = Double(value)
        if connection.isDemo { connection.setDemoSpeed(value) }
        else { connection.startDemo(at: value) }
    }
    private func openInstrument() {
        if let showInstrument { showInstrument() }
        else { dismiss() }
    }
}
