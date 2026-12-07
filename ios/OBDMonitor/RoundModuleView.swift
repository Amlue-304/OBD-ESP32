import SwiftUI
import CoreBluetooth

struct RoundModuleView: View {
    @ObservedObject var model: RoundCompanion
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
                    if model.ready || model.connecting {
                        Button(model.ready ? "断开圆盘" : "取消连接", role: .destructive) { model.stop() }
                    } else {
                        Button("重新连接") { model.scan() }
                    }
                } footer: {
                    if model.ready { Text("已同步时间；油量设置会自动同步到圆盘。") }
                    else { Text("在圆盘「设置 › 蓝牙」里，点「手机 App」下的「连接」。") }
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
                        Text("这里只读取圆盘在仪表页取得的上次油量。")
                    }
                }
                Section {
                    Button("更换圆盘") { model.stop(); model.scan(automatically: false) }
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
        .onAppear {
            if !attemptedAutoConnection {
                attemptedAutoConnection = true
                model.scan()
            }
        }
    }
}
