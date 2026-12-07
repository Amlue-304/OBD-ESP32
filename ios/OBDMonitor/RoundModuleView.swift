import SwiftUI
import CoreBluetooth

struct RoundModuleView: View {
    @ObservedObject var model: MapCompanion
    @State private var choosingDestination = false
    @State private var offlineMaps = false
    @State private var choosingStyle = false
    @State private var attemptedAutoConnection = false
    @Environment(\.dismiss) private var dismiss
    var body: some View {
        NavigationStack {
            List {
                Section {
                    HStack(spacing: 12) {
                        if model.connecting { ProgressView().controlSize(.small) }
                        else {
                            Image(systemName: model.ready ? "checkmark.circle.fill" : "antenna.radiowaves.left.and.right")
                                .foregroundStyle(MonitorPalette.accent)
                                .accessibilityHidden(true)
                        }
                        VStack(alignment: .leading, spacing: 4) {
                            Text(model.ready ? "圆盘已连接" : model.connecting ? "正在连接" : "圆盘未连接")
                                .font(.headline)
                            Text(model.status).font(.subheadline).foregroundStyle(.secondary)
                        }
                    }
                    if model.ready || model.connecting || model.sharing {
                        Button(model.ready ? "断开圆盘" : "取消连接", role: .destructive) { model.stop() }
                    } else {
                        Button("重新连接") { model.scan() }
                    }
                } footer: {
                    if model.roundMapPageClosed { Text("打开圆盘的「地图」即可显示导航。") }
                    else if !model.ready { Text("请确认圆盘已开机。旧版固件需先打开圆盘地图。") }
                }
                if !model.devices.isEmpty {
                    Section("附近圆盘") {
                        ForEach(model.devices, id: \.identifier) { device in
                            Button(device.name ?? "OBD MAP") { model.connect(device) }
                        }
                    }
                }
                if model.fuelReadActive {
                    Section {
                        Text(model.fuelReadStatus).font(.footnote)
                    } header: {
                        Text("仪表页缓存")
                    } footer: {
                        Text("这里只读取圆盘在仪表页取得的上次油量，不会在地图页查询 CX。")
                    }
                }
                NavigationControls(model: model, chooseDestination: { choosingDestination = true })
                Section("模拟路线") {
                    if model.demoMode == .stopped {
                        Button { model.setDemoMode(.playing) } label: {
                            Label("在圆盘开始模拟", systemImage: "play.fill")
                        }
                        .disabled(!model.canControlDemo || model.navigationActive || model.demoChanging)
                    } else {
                        Button { model.setDemoMode(model.demoMode == .paused ? .playing : .paused) } label: {
                            Label(model.demoMode == .paused ? "继续模拟" : "暂停模拟",
                                  systemImage: model.demoMode == .paused ? "play.fill" : "pause.fill")
                        }
                        .disabled(!model.canControlDemo || model.demoChanging)
                        Button("结束模拟", role: .destructive) { model.setDemoMode(.stopped) }
                            .disabled(!model.canControlDemo)
                    }
                    Text(model.demoStatus).font(.footnote).foregroundStyle(.secondary)
                }
                Section {
                    Button { choosingStyle = true } label: {
                        HStack {
                            Label("地图模式", systemImage: "circle.lefthalf.filled")
                            Spacer()
                            Text(model.mapStyle.title).foregroundStyle(.secondary)
                        }
                    }
                    Button { offlineMaps = true } label: { Label("离线地图", systemImage: "map") }
                    DisclosureGroup("更多选项") {
                        Toggle("手机生成地图", isOn: Binding(get: { model.phoneMapEnabled }, set: { model.setPhoneMapPrototype($0) }))
                        Text(model.phoneMapEnabled ? "圆盘无需 Wi-Fi" : "已选用圆盘 Wi-Fi 地图")
                            .font(.caption).foregroundStyle(.secondary)
                        Button("更换圆盘") { model.stop(); model.scan(automatically: false) }
                        DisclosureGroup("连接诊断") {
                            Text(model.phoneMapStatus).font(.footnote).foregroundStyle(.secondary)
                        }
                    }
                }
            }
            .navigationTitle("圆盘")
            .navigationBarTitleDisplayMode(.inline)
            .toolbar {
                ToolbarItem(placement: .cancellationAction) {
                    Button { dismiss() } label: { Label("返回", systemImage: "chevron.left") }
                }
            }
            .scrollContentBackground(.hidden)
            .background(MonitorPalette.background)
            .tint(MonitorPalette.accent)
        }
        // A sheet attached to a List/Section can lose its presenter as rows
        // update. Keep this presenter outside the list and its NavigationStack.
        .sheet(isPresented: $choosingDestination) {
            NavigationDestinationView(selectionLabel: model.ready && model.sharing ? "预览路线" : "确认目的地",
                                      origin: model.currentCoordinate) { model.selectNavigationDestination($0) }
        }
        .sheet(isPresented: $offlineMaps) { PhoneOfflineMapsView(model: model) }
        .sheet(isPresented: $choosingStyle) { MapStylePicker(model: model) }
        .onAppear {
            #if DEBUG
            if ProcessInfo.processInfo.arguments.contains("--map-styles") { choosingStyle = true }
            #endif
            if !attemptedAutoConnection {
                attemptedAutoConnection = true
                model.scan()
            }
        }
    }
}
