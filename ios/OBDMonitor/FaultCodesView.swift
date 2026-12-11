import SwiftUI

struct FaultCodesView: View {
    @ObservedObject var connection: OBDConnection
    let connect: () -> Void
    let goHome: () -> Void

    private var connected: Bool { connection.isMonitoring && !connection.isDemo }
    private var scan: FaultCodeScan? { connection.faultCodeScan }

    var body: some View {
        NavigationStack {
            List {
                Section {
                    if let next = scan?.next {
                        ProgressView("正在读取\(next.title)")
                    } else if connected {
                        Button(scan == nil ? "读取故障码" : "重新读取", action: connection.readFaultCodes)
                            .accessibilityIdentifier("read-fault-codes")
                    } else if connection.isBusy {
                        ProgressView(connection.status)
                    } else {
                        Button("连接 OBDLink CX", action: connect)
                    }
                } footer: {
                    Text(connected ? "通用 OBD-II 排放诊断 · 只读" : connection.detail)
                }

                if let scan {
                    ForEach(FaultCodeKind.allCases) { kind in
                        Section(kind.title) {
                            if let sources = scan.results[kind] {
                                ForEach(sources) { source in sourceRow(source) }
                            } else {
                                Text(scan.next == kind ? "读取中" : "等待读取")
                                    .foregroundStyle(.secondary)
                            }
                        }
                    }
                }
            }
            .scrollContentBackground(.hidden)
            .background(MonitorPalette.background)
            .navigationTitle("故障码")
            .navigationBarTitleDisplayMode(.inline)
            .tint(MonitorPalette.accent)
            .toolbar {
                ToolbarItem(placement: .topBarLeading) {
                    Button(action: goHome) { Label("返回手机直连 OBD", systemImage: "chevron.left") }
                }
            }
        }
    }

    private func sourceRow(_ source: FaultCodeSource) -> some View {
        VStack(alignment: .leading, spacing: 6) {
            Text("ECU \(source.id)")
                .font(.caption.monospaced())
                .foregroundStyle(.secondary)
            switch source.result {
            case .codes(let codes):
                if codes.isEmpty {
                    Text("无故障码")
                } else {
                    ForEach(codes) { code in
                        Text(code.value).font(.body.monospaced().weight(.semibold))
                        if let explanation = code.explanation {
                            Text(explanation).font(.subheadline).foregroundStyle(.secondary)
                        }
                    }
                }
            case .noReply:
                Text("ECU 未返回有效回复").foregroundStyle(.secondary)
            case .invalidReply:
                Text("回复格式异常").foregroundStyle(.secondary)
            case .rejected(let reason):
                Text(String(format: "ECU 拒绝查询（%02X）", reason)).foregroundStyle(.secondary)
            }
        }
        .padding(.vertical, 3)
        .accessibilityElement(children: .combine)
    }
}
