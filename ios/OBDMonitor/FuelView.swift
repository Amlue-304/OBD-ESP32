import SwiftUI

struct FuelView: View {
    @ObservedObject var connection: OBDConnection
    @ObservedObject var round: RoundCompanion
    let connect: () -> Void
    let openMap: () -> Void
    let goHome: () -> Void

    @State private var showingNewVehicle = false
    @State private var showingRawOptions = false
    @State private var newVehicleName = ""
    @State private var newVehicleCapacity = ""
    @State private var capacityText = ""
    @State private var litersText = ""
    @State private var odometerText = ""
    @State private var manualRawText = ""
    @State private var message = ""

    private var profile: FuelVehicleProfile? { connection.fuelGarage.active }
    private var fuelPercent: Double? { connection.value(for: .fuelLevel) }
    private var recentRoundSample: FuelSensorSnapshot? {
        guard let sample = round.fuelSample,
              Date().timeIntervalSince(sample.date) >= 0,
              Date().timeIntervalSince(sample.date) <= 300 else { return nil }
        return sample
    }
    private var fuelMode: String {
        guard let profile else { return "等待车辆" }
        if !profile.calibrationAnchors.isEmpty { return "已标定" }
        return profile.calibrationEnabled ? "等待满油读数" : "OBD 原值"
    }
    private func number(_ text: String) -> Double? {
        Double(text.replacingOccurrences(of: ",", with: "."))
    }
    private func syncRound() {
        round.syncFuelLog()
        openMap()
    }
    private func readRound() {
        round.requestFuelSample()
        openMap()
    }
    private func rememberBefore() {
        let raw = number(manualRawText) ?? recentRoundSample?.percent
        message = connection.rememberFuelBefore(raw) ? "已记录加油前读数" : "请先取得 OBD 油量读数"
    }
    private func saveFull() {
        guard let liters = number(litersText), let km = number(odometerText) else {
            message = "请填写升数和总里程"; return
        }
        let roundPercent = recentRoundSample.flatMap { sample -> Double? in
            guard let before = profile?.pendingBefore else { return sample.percent }
            return sample.date > before.date ? sample.percent : nil
        }
        if connection.recordFullFuel(liters: liters, odometerKm: km,
                                     manualRawPercent: number(manualRawText) ?? roundPercent) {
            message = "已保存满箱记录"
            litersText = ""
            odometerText = ""
            manualRawText = ""
        } else { message = "请检查升数和递增的总里程" }
    }

    var body: some View {
        NavigationStack {
            ScrollView {
                VStack(alignment: .leading, spacing: 18) {
                    HStack(spacing: 13) {
                        Button(action: goHome) {
                            Image(systemName: "chevron.left")
                                .font(.system(size: 15, weight: .bold))
                                .frame(width: 40, height: 40)
                                .background(MonitorPalette.surface, in: RoundedRectangle(cornerRadius: 13))
                        }
                        .accessibilityLabel("返回主页")
                        VStack(alignment: .leading, spacing: 2) {
                            Text("车辆数据")
                                .font(.system(size: 11, weight: .bold, design: .monospaced))
                                .tracking(1.5).foregroundStyle(MonitorPalette.accent)
                            Text("燃油").font(.system(size: 22, weight: .bold, design: .rounded))
                        }
                        Spacer()
                        NavigationLink { settingsPage } label: {
                            Image(systemName: "gearshape")
                                .font(.system(size: 17, weight: .medium))
                                .frame(width: 40, height: 40)
                                .background(MonitorPalette.surface, in: RoundedRectangle(cornerRadius: 13))
                        }
                        .accessibilityLabel("燃油设置")
                    }

                    VStack(alignment: .leading, spacing: 12) {
                        HStack {
                            Text(profile?.name ?? "未选择车辆")
                                .font(.subheadline.weight(.medium))
                                .foregroundStyle(MonitorPalette.muted)
                            Spacer()
                            Text(fuelMode).font(.caption.weight(.semibold))
                                .foregroundStyle(MonitorPalette.accent)
                        }
                        HStack(alignment: .firstTextBaseline, spacing: 5) {
                            Text(fuelPercent.map { String(format: "%.0f", $0) } ?? "—")
                                .font(.system(size: 72, weight: .semibold, design: .rounded))
                                .monospacedDigit()
                            Text("%").font(.title2)
                        }
                        if let percent = fuelPercent {
                            ProgressView(value: min(100, max(0, percent)), total: 100).tint(MonitorPalette.accent)
                            if let capacity = profile?.tankLiters {
                                Text(String(format: "约剩余 %.1f L", capacity * percent / 100))
                                    .font(.subheadline.monospacedDigit()).foregroundStyle(.secondary)
                            }
                        } else {
                            Text("等待 OBD 油量数据").font(.subheadline).foregroundStyle(.secondary)
                        }
                    }
                    .padding(22).frame(maxWidth: .infinity, alignment: .leading)
                    .background(MonitorPalette.elevated, in: RoundedRectangle(cornerRadius: 24))
                    .overlay(RoundedRectangle(cornerRadius: 24).stroke(MonitorPalette.accent.opacity(0.2), lineWidth: 1))

                    HStack(spacing: 10) {
                        NavigationLink { refuelPage } label: {
                            Label("记录加油", systemImage: "fuelpump.fill").frame(maxWidth: .infinity)
                        }
                        .buttonStyle(.borderedProminent)
                        .tint(MonitorPalette.accent)
                        .foregroundStyle(MonitorPalette.background)
                        Button(action: syncRound) {
                            Label("同步圆盘", systemImage: "arrow.triangle.2.circlepath")
                                .frame(maxWidth: .infinity)
                        }
                        .buttonStyle(.bordered)
                        .tint(MonitorPalette.accent)
                    }
                    Text(round.fuelSyncStatus + " · " + round.fuelLogStatus)
                        .font(.footnote).foregroundStyle(.secondary)

                    if let consumption = profile?.consumptionLitersPer100Km {
                        HStack {
                            Text("最近满箱油耗").foregroundStyle(.secondary)
                            Spacer()
                            Text(String(format: "%.1f L/100 km", consumption)).monospacedDigit()
                        }
                        .padding(16)
                        .background(MonitorPalette.surface, in: RoundedRectangle(cornerRadius: 16))
                        .overlay(RoundedRectangle(cornerRadius: 16).stroke(MonitorPalette.border, lineWidth: 1))
                    }

                    autoCard

                    HStack {
                        MonitorConnectionBadge(connection: connection)
                        Spacer()
                        if !connection.isMonitoring && !connection.isBusy {
                            Button("连接 CX", action: connect)
                        }
                    }
                }
                .padding(20)
            }
            .background(MonitorPalette.background.ignoresSafeArea())
            .toolbar(.hidden, for: .navigationBar)
        }
        .tint(MonitorPalette.accent)
        .preferredColorScheme(.dark)
        .onAppear { capacityText = profile?.tankLiters.map { String($0) } ?? "" }
        .onChange(of: connection.fuelGarage.selectedID) { _, _ in
            capacityText = profile?.tankLiters.map { String($0) } ?? ""
        }
        .sheet(isPresented: $showingNewVehicle) { newVehicleSheet }
    }

    /// Figures the display logs by itself; the tank capacity is the one input.
    @ViewBuilder private var autoCard: some View {
        if let profile {
            VStack(alignment: .leading, spacing: 10) {
                HStack {
                    Text("自动记录").font(.subheadline.weight(.semibold))
                    Spacer()
                    Text(String(format: "%d 次行程 · %.0f km", profile.runs?.count ?? 0, profile.trackedKm))
                        .font(.caption.monospacedDigit()).foregroundStyle(.secondary)
                }
                if profile.tankLiters == nil {
                    NavigationLink { settingsPage } label: {
                        Label("填写一次油箱容积，即可自动估算加油量、油耗和续航", systemImage: "gauge.with.needle")
                            .font(.footnote)
                    }
                } else if let auto = profile.autoConsumption {
                    HStack {
                        Text("自动油耗").foregroundStyle(.secondary)
                        Spacer()
                        Text(String(format: "%.1f L/100 km", auto.litersPer100Km)).monospacedDigit()
                    }
                    if let raw = connection.rawFuelPercent, let range = profile.autoRangeKm(rawPercent: raw) {
                        HStack {
                            Text("续航").foregroundStyle(.secondary)
                            Spacer()
                            Text(String(format: "约 %.0f km", range)).monospacedDigit()
                        }
                    }
                    Text(String(format: "按最近 %.0f km 的油位下降计算", auto.km))
                        .font(.caption).foregroundStyle(.secondary)
                } else {
                    Text("油耗需要约 50 km 的连续行程记录").font(.footnote).foregroundStyle(.secondary)
                }
                ForEach(Array(profile.autoRefuels.suffix(3).reversed())) { refuel in
                    HStack {
                        Image(systemName: "fuelpump").foregroundStyle(MonitorPalette.accent)
                        Text(refuel.date.map { $0.formatted(date: .abbreviated, time: .shortened) } ?? "加油")
                        Spacer()
                        Text(refuel.liters.map { String(format: "≈ %.0f L", $0) } ??
                             String(format: "%.0f%% → %.0f%%", refuel.beforePercent, refuel.afterPercent))
                            .monospacedDigit()
                    }
                    .font(.footnote)
                }
            }
            .padding(16)
            .background(MonitorPalette.surface, in: RoundedRectangle(cornerRadius: 16))
            .overlay(RoundedRectangle(cornerRadius: 16).stroke(MonitorPalette.border, lineWidth: 1))
        }
    }

    private var refuelPage: some View {
        Form {
            Section("加油前") {
                Button("记录当前油量") { rememberBefore() }
                if profile?.pendingBefore != nil {
                    Label("加油前读数已保存", systemImage: "checkmark.circle.fill")
                        .foregroundStyle(.mint)
                }
            }
            Section("加满后") {
                TextField("加油升数", text: $litersText).keyboardType(.decimalPad)
                TextField("总里程 km", text: $odometerText).keyboardType(.decimalPad)
                Button("保存满箱记录") { saveFull() }
                    .disabled(litersText.isEmpty || odometerText.isEmpty)
            }
            Section {
                DisclosureGroup("OBD 读数与手动输入", isExpanded: $showingRawOptions) {
                    if let raw = connection.rawFuelPercent {
                        Text(String(format: "CX 当前 %.1f%%", raw)).monospacedDigit()
                    } else if let sample = recentRoundSample {
                        Text(String(format: "圆盘最近 %.1f%%", sample.percent)).monospacedDigit()
                    } else {
                        Text("当前没有新鲜读数").foregroundStyle(.secondary)
                    }
                    Button("读取圆盘上次 OBD 油量") { readRound() }
                    if round.fuelReadStatus != "尚未读取圆盘油量" {
                        Text(round.fuelReadStatus).font(.footnote).foregroundStyle(.secondary)
                    }
                    TextField("手动输入 OBD 原值 %", text: $manualRawText).keyboardType(.decimalPad)
                }
            } footer: {
                Text("圆盘会自动记录加油，这里的手动记录是可选的，用于校正。先在圆盘仪表页连接 CX，等油量出现；再在圆盘「设置 › 蓝牙」连接手机，5 分钟内读取上次读数。没有读数也可保存加油量和里程。")
            }
            if !message.isEmpty {
                Section { Text(message).foregroundStyle(.mint) }
            }
            if let fills = profile?.fills, !fills.isEmpty {
                Section("历史记录") {
                    ForEach(Array(fills.suffix(5).reversed())) { fill in
                        Text(String(format: "%.0f km · %.2f L", fill.odometerKm, fill.litersAdded))
                            .monospacedDigit()
                    }
                }
            }
        }
        .scrollContentBackground(.hidden)
        .background(MonitorPalette.background)
        .navigationTitle("加油记录")
        .navigationBarTitleDisplayMode(.inline)
    }

    private var settingsPage: some View {
        Form {
            Section("车辆") {
                Picker("当前车辆", selection: Binding(get: { connection.fuelGarage.selectedID },
                                                     set: { connection.selectFuelVehicle($0) })) {
                    ForEach(connection.fuelGarage.profiles) { vehicle in
                        Text(vehicle.name).tag(vehicle.id)
                    }
                }
                Button("添加车辆") { showingNewVehicle = true }
                HStack {
                    TextField("油箱容量 L", text: $capacityText).keyboardType(.decimalPad)
                    Button("保存") {
                        if capacityText.trimmingCharacters(in: .whitespacesAndNewlines).isEmpty {
                            connection.setFuelTankLiters(nil)
                        } else if let liters = number(capacityText), liters > 0, liters < 200 {
                            connection.setFuelTankLiters(liters)
                        } else { message = "请输入有效油箱容量" }
                    }
                }
            }
            Section("油量显示") {
                Toggle("校准 OBD 油量", isOn: Binding(get: { profile?.calibrationEnabled ?? false },
                                                    set: { connection.setFuelCalibrationEnabled($0) }))
                Text(profile?.calibrationEnabled == true ? "加满时记录读数，标定会逐步完善。" : "默认显示车辆 OBD 原值。")
                    .font(.footnote).foregroundStyle(.secondary)
            }
            Section("圆盘") {
                Button("同步当前车辆设置与行程") { syncRound() }
                Text(round.fuelSyncStatus).font(.footnote).foregroundStyle(.secondary)
                Text(round.fuelLogStatus).font(.footnote).foregroundStyle(.secondary)
            }
            if !message.isEmpty {
                Section { Text(message).foregroundStyle(.mint) }
            }
        }
        .scrollContentBackground(.hidden)
        .background(MonitorPalette.background)
        .navigationTitle("燃油设置")
        .navigationBarTitleDisplayMode(.inline)
    }

    private var newVehicleSheet: some View {
        NavigationStack {
            Form {
                TextField("车辆名称", text: $newVehicleName)
                TextField("油箱容量（升，可选）", text: $newVehicleCapacity).keyboardType(.decimalPad)
            }
            .navigationTitle("添加车辆")
            .toolbar {
                ToolbarItem(placement: .cancellationAction) {
                    Button("取消") { showingNewVehicle = false }
                }
                ToolbarItem(placement: .confirmationAction) {
                    Button("添加") {
                        connection.addFuelVehicle(name: newVehicleName, tankLiters: number(newVehicleCapacity))
                        showingNewVehicle = false
                        newVehicleName = ""
                        newVehicleCapacity = ""
                    }
                    .disabled(newVehicleName.trimmingCharacters(in: .whitespacesAndNewlines).isEmpty)
                }
            }
        }
        .preferredColorScheme(.dark)
    }
}
