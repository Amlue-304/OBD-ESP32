import SwiftUI

/// Region manifests and raw tiles live on the phone, separately from the
/// disposable rendered-image LRU. Leaving this screen pauses the download.
struct PhoneOfflineMapsView: View {
    @ObservedObject var model: MapCompanion
    @Environment(\.dismiss) private var dismiss
    @State private var stats = PhoneMapCacheStats()
    @State private var packs: [PhoneOfflinePack] = []
    @State private var radius = 1000
    @State private var choosingArea = false
    @State private var creating = false
    @State private var downloading: String?
    @State private var preparingWidth: Int?
    @State private var preparationMessage = ""
    @State private var progress = 0.0
    @State private var message = ""
    @State private var work: Task<Void,Never>?
    private var busy: Bool { creating || downloading != nil || preparingWidth != nil }
    var body: some View {
        NavigationStack {
            List {
                Section("地图缓存") {
                    Toggle("圆盘底图仅使用缓存", isOn: $model.offlineMapsOnly)
                    Text("临时缓存 \(megabytes(stats.automaticBytes)) / 128 MB；保存区域 \(megabytes(stats.savedBytes)) / 256 MB")
                        .font(.footnote)
                    Text("圆盘用过的底图会暂时缓存。保存区域后可离线显示，搜索地点和重新算路仍需联网。")
                        .font(.footnote).foregroundStyle(.secondary)
                    Button("清理临时缓存") {
                        Task { do { try await PhoneTileStore.shared.clearAutomatic();await refresh() } catch { message = error.localizedDescription } }
                    }.disabled(busy || model.sharing)
                    if model.sharing { Text("断开圆盘后可清理临时缓存。").font(.caption).foregroundStyle(.secondary) }
                }
                if model.phoneMapEnabled, model.mapStyle != .greenRadar {
                    Section("提前准备圆盘地图") {
                        if let preparingWidth {
                            ProgressView("正在预生成 \(preparingWidth) 米地图")
                            Button("停止准备", role: .cancel) { work?.cancel() }
                        } else {
                            Button("预生成当前位置附近") {
                                if let point = model.offlineAreaCenter { prepareNearby(point, style: model.mapStyle) }
                            }.disabled(busy || model.offlineAreaCenter == nil || model.navigationActive || model.navigationPlanning || model.navigationStarting)
                        }
                        Text("用手机已有的地图数据准备「\(model.mapStyle.title)」的 150、400、1000 米地图。需要有效定位，可在出发前操作。")
                            .font(.footnote).foregroundStyle(.secondary)
                        if !preparationMessage.isEmpty { Text(preparationMessage).font(.footnote) }
                    }
                }
                Section("保存区域") {
                    Picker("范围半径", selection: $radius) {
                        Text("1 公里").tag(1000);Text("3 公里").tag(3000);Text("5 公里").tag(5000)
                    }
                    Button("保存当前位置附近") {
                        if let center = model.offlineAreaCenter { saveArea(NavDestination(name: "当前位置附近", coordinate: center)) }
                    }.disabled(busy || model.offlineMapsOnly || model.offlineAreaCenter == nil)
                    Button("选择其他区域…") { choosingArea = true }
                        .disabled(busy || model.offlineMapsOnly)
                    if creating { ProgressView("正在准备区域") }
                    Text("下载新区域需要手机联网。")
                        .font(.footnote).foregroundStyle(.secondary)
                }
                Section("已保存区域") {
                    if packs.isEmpty { Text("尚未保存区域").foregroundStyle(.secondary) }
                    ForEach(packs) { pack in
                        VStack(alignment: .leading, spacing: 8) {
                            Text(pack.name).font(.headline)
                            Text("\(pack.ready)/\(pack.tiles.count) 张 · 数据源 \(pack.source.fetched.formatted(date: .numeric,time: .omitted))")
                                .font(.caption).foregroundStyle(.secondary)
                            if downloading == pack.id {
                                ProgressView(value: progress)
                                Button("暂停") { work?.cancel() }
                            } else {
                                HStack {
                                    if !pack.complete { Button("继续保存") { download(pack.id) }.disabled(busy || model.offlineMapsOnly) }
                                    else { Label("可离线使用", systemImage: "checkmark.circle") }
                                    Spacer()
                                    Button("删除", role: .destructive) {
                                        Task { do { try await PhoneTileStore.shared.deletePack(pack.id);await refresh() } catch { message = error.localizedDescription } }
                                    }.disabled(busy)
                                }
                            }
                        }
                    }
                    if !message.isEmpty { Text(message).font(.footnote) }
                }
                DisclosureGroup("地图数据与服务") {
                    Text("OpenFreeMap 提供圆盘底图。Apple 地图提供选点、地点搜索和路线预览。FOSSGIS 提供在线驾车算路。")
                        .font(.caption).foregroundStyle(.secondary)
                    Link("OpenFreeMap 离线下载规则", destination: URL(string: "https://openfreemap.org/tos/")!)
                        .font(.caption)
                }
                Text("OpenFreeMap · © OpenMapTiles · © OpenStreetMap contributors")
                    .font(.caption).foregroundStyle(.secondary)
            }
            .navigationTitle("离线地图")
            .toolbar { Button("完成") { dismiss() } }
        }
        .task { await refresh() }
        .onDisappear { work?.cancel() }
        .sheet(isPresented: $choosingArea) {
            NavigationDestinationView(title: "选择离线区域中心", selectionLabel: "保存周围区域", origin: model.currentCoordinate) { area in
                saveArea(area)
            }
        }
    }
    private func megabytes(_ n: Int) -> String { String(format:"%.1f MB",Double(n)/1048576) }
    @MainActor private func refresh() async {
        do { stats = try await PhoneTileStore.shared.stats();packs = try await PhoneTileStore.shared.packs() }
        catch { message = error.localizedDescription }
    }
    private func prepareNearby(_ point: NavCoordinate, style: MapVisualStyle) {
        guard !busy, style != .greenRadar else { return }
        preparingWidth = 150
        preparationMessage = ""
        work = Task(priority: .utility) { @MainActor in
            var prepared: [Int] = []
            defer { preparingWidth = nil }
            do {
                for width in [150, 400, 1000] {
                    try Task.checkCancellation()
                    preparingWidth = width
                    do {
                        try await PhoneTileStore.shared.prepareCachedWindow(at: point, width: width, style: style)
                        prepared.append(width)
                    } catch PhoneMapCacheError.outsideSavedArea { continue }
                }
                try Task.checkCancellation()
                preparationMessage = prepared.isEmpty ? "当前位置附近还没有完整的缓存，请先保存区域。"
                    : "手机已预生成 \(prepared.map(String.init).joined(separator: "、")) 米地图。使用时会通过蓝牙同步到圆盘。"
            } catch is CancellationError {
                preparationMessage = "已停止准备，已生成的地图保留。"
            } catch { preparationMessage = error.localizedDescription }
            await refresh()
        }
    }
    private func saveArea(_ area: NavDestination) {
        guard !busy, !model.offlineMapsOnly else { return }
        creating = true; message = ""
        work = Task { @MainActor in
            do {
                let id = try await PhoneTileStore.shared.createArea(name: area.name, center: area.coordinate, radius: Double(radius))
                try Task.checkCancellation()
                await refresh()
                try Task.checkCancellation()
                creating = false; download(id)
            } catch is CancellationError { creating = false }
            catch { creating = false; message = error.localizedDescription }
        }
    }
    private func download(_ id: String) {
        downloading = id;progress = 0;message = "正在保存，可暂停"
        work = Task { @MainActor in
            do {
                try await PhoneTileStore.shared.downloadPack(id) { value in Task { @MainActor in if downloading == id { progress = value } } }
                message = "区域已保存，可离线使用"
            } catch is CancellationError { message = "已暂停，已保存的数据保留" }
            catch { message = error.localizedDescription }
            downloading = nil;await refresh()
        }
    }
}
