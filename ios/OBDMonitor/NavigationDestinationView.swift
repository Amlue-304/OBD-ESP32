import SwiftUI
import MapKit

/// Selection/search stays on the phone; only an explicitly selected destination
/// is used for a route request. Navigation coordinates remain WGS84.
struct NavigationDestinationView: View {
    var title = "选择目的地"
    var selectionLabel = "用作目的地"
    let origin: NavCoordinate?
    let choose: (NavDestination) -> Void
    @Environment(\.dismiss) private var dismiss
    @State private var camera: MapCameraPosition = .automatic
    @State private var query = ""
    @State private var selection: NavDestination?
    @State private var results: [MKMapItem] = []
    @State private var search: MKLocalSearch?
    @State private var searchGeneration = UUID()
    @State private var searching = false
    @State private var message = "搜索地点，或轻点地图选点"
    var body: some View {
        NavigationStack {
            VStack(spacing: 10) {
                HStack {
                    TextField("地址、车站或地点名称", text: $query).textFieldStyle(.roundedBorder)
                        .submitLabel(.search).onSubmit { runSearch() }
                    Button("搜索") { runSearch() }.disabled(query.trimmingCharacters(in: .whitespaces).isEmpty || searching)
                }.padding(.horizontal)
                if !message.isEmpty { Text(message).font(.footnote).foregroundStyle(.secondary) }
                if !results.isEmpty {
                    ScrollView {
                        VStack(alignment: .leading, spacing: 0) {
                            ForEach(Array(results.enumerated()), id: \.offset) { _, item in
                                Button {
                                    let p = item.placemark.coordinate
                                    setSelection(NavDestination(name: item.name ?? "所选位置", coordinate: NavCoordinate(latitude: p.latitude, longitude: p.longitude)))
                                    results = []
                                } label: {
                                    VStack(alignment: .leading) {
                                        Text(item.name ?? "所选位置")
                                        Text(item.placemark.title ?? "").font(.caption).foregroundStyle(.secondary)
                                    }.frame(maxWidth: .infinity, alignment: .leading).padding(10)
                                }
                            }
                        }
                    }.frame(maxHeight: 180)
                }
                MapReader { proxy in
                    Map(position: $camera) {
                        if let origin { Annotation("当前位置", coordinate: coordinate(origin)) { Image(systemName: "location.circle.fill").font(.title).foregroundStyle(.blue) } }
                        if let selection { Marker(selection.name, coordinate: coordinate(selection.coordinate)).tint(.purple) }
                    }
                    .onTapGesture { point in
                        guard let c = proxy.convert(point, from: .local) else { return }
                        setSelection(NavDestination(name: "地图选点", coordinate: NavCoordinate(latitude: c.latitude, longitude: c.longitude)), moveCamera: false)
                    }
                }
                if let selection {
                    Text(selection.name).font(.headline).padding(.horizontal)
                    Button(selectionLabel) { choose(selection);dismiss() }
                        .buttonStyle(.borderedProminent).controlSize(.large).padding(.bottom)
                }
            }
            .navigationTitle(title).navigationBarTitleDisplayMode(.inline)
            .toolbar { Button("取消") { dismiss() } }
            .onAppear {
                let p = origin ?? NavCoordinate(latitude: 35.681236, longitude: 139.767125)
                camera = .region(MKCoordinateRegion(center: coordinate(p), latitudinalMeters: origin == nil ? 5000 : 1800, longitudinalMeters: origin == nil ? 5000 : 1800))
            }
            .onDisappear { searchGeneration = UUID();search?.cancel() }
        }
    }
    private func coordinate(_ p: NavCoordinate) -> CLLocationCoordinate2D { CLLocationCoordinate2D(latitude: p.latitude, longitude: p.longitude) }
    private func setSelection(_ value: NavDestination, moveCamera: Bool = true) {
        guard value.coordinate.valid else { return }
        selection = value;message = ""
        if moveCamera { camera = .region(MKCoordinateRegion(center: coordinate(value.coordinate), latitudinalMeters: 1200, longitudinalMeters: 1200)) }
    }
    private func runSearch() {
        let text = query.trimmingCharacters(in: .whitespacesAndNewlines);guard !text.isEmpty else { return }
        search?.cancel();searching = true;let generation = UUID();searchGeneration = generation
        let request = MKLocalSearch.Request();request.naturalLanguageQuery = text
        if let origin { request.region = MKCoordinateRegion(center: coordinate(origin), latitudinalMeters: 40_000, longitudinalMeters: 40_000) }
        let pending = MKLocalSearch(request: request);search = pending
        pending.start { response, error in
            guard searchGeneration == generation else { return }
            searching = false
            if error != nil { message = "搜索暂不可用，也可以在地图上选点";return }
            results = Array((response?.mapItems ?? []).prefix(12))
            message = results.isEmpty ? "没有找到地点，可换一个名称或在地图上选点" : "请选择搜索结果"
        }
    }
}

struct NavigationControls: View {
    @ObservedObject var model: MapCompanion
    let chooseDestination: () -> Void
    private let turns = ["继续直行", "左转", "右转", "靠左行驶", "靠右行驶", "向左急转", "向右急转", "掉头", "环岛", "到达", "汇入", "左侧匝道", "右侧匝道"]
    var body: some View {
        Section("驾车导航") {
            Button(model.destination == nil ? "选择目的地" : "更换目的地", action: chooseDestination)
                .buttonStyle(.borderless)
            if let destination = model.destination { Text(destination.name).font(.headline) }
            Text(navigationStatus).font(.footnote).foregroundStyle(.secondary)
            if model.navigationStarting || model.navigationPlanning {
                if model.navigationPlanning { ProgressView(model.navigationActive ? "正在重算路线" : "正在计算路线预览") }
                else { ProgressView("等待定位") }
                if !model.navigationActive { Button("取消规划", role: .cancel) { model.stopNavigation() } }
            }
            if model.navigationActive {
                if let mode = model.activeRoutePreference, let route = model.plannedRoute {
                    Label(mode.title, systemImage: "point.topleft.down.to.point.bottomright.curvepath")
                    Text("\(estimate(route))（未计实时路况）").font(.footnote).foregroundStyle(.secondary)
                    DisclosureGroup("路线预览") {
                        NavigationRoutePreview(routes: [NavRouteChoice(preference: mode, route: route)], selected: mode)
                    }
                }
                if model.navigationUploadProgress < 1 { ProgressView(value: model.navigationUploadProgress) { Text("同步路线到圆盘") } }
                else if model.navigationGuidance.arrived { Label("已到达目的地", systemImage: "flag.checkered") }
                else if model.navigationGuidance.offRoute { Label("已偏离路线", systemImage: "arrow.triangle.branch") }
                else if model.navigationGuidance.waitingToJoin {
                    Label("等待驶入路线", systemImage: "arrow.triangle.branch")
                    if let meters = model.navigationGuidance.approachMeters {
                        Text("距路线起点约 \(Int(meters.rounded())) 米").font(.subheadline)
                    }
                }
                else if model.navigationGuidance.paused { Label("等待有效定位", systemImage: "location.slash") }
                else {
                    let g = model.navigationGuidance
                    Text("\(turns[min(Int(g.turn), turns.count - 1)]) · \(Int(g.nextMeters.rounded())) 米").font(.headline)
                    if !g.road.isEmpty { Text(g.road).font(.subheadline) }
                }
                Button("结束导航", role: .destructive) { model.stopNavigation() }
            } else if model.destination != nil, !model.navigationStarting, !model.navigationPlanning {
                if let comparison = model.routeComparison { routeChoices(comparison) }
                Button(model.routeComparison == nil ? "预览路线" : "重新规划路线") { model.previewRoutes() }
                    .disabled(!model.ready || !model.sharing)
            }
            DisclosureGroup("路线服务与数据来源") {
                Text("预览使用 FOSSGIS 的 Valhalla（避开高速）和 OSRM（常规路线）；这两个服务失败时改用 Apple 地图。预览与重算会把当前位置和目的地发给这些服务。地图 © OpenStreetMap 贡献者。")
                    .font(.caption).foregroundStyle(.secondary)
                Link("地图纠错", destination: URL(string: "https://www.openstreetmap.org/fixthemap")!).font(.caption)
            }
        }
    }
    private var navigationStatus: String {
        if !model.navigationActive, !model.ready || !model.sharing {
            return model.destination == nil ? "可以先选择目的地" : "连接圆盘并开始分享定位后，即可预览路线"
        }
        return model.navigationStatus
    }
    private func estimate(_ route: NavRoute) -> String {
        String(format: "%.1f 公里 · 约 %d 分钟", route.meters / 1000, Int(ceil(route.seconds / 60)))
    }
    @ViewBuilder private func routeChoices(_ comparison: NavRouteComparison) -> some View {
        ForEach(NavRoutePreference.allCases, id: \.self) { mode in
            if case .success(let route)? = comparison.results[mode] {
                let selected = comparison.selection == mode
                Button { model.selectPreviewRoute(mode) } label: {
                    HStack {
                        Image(systemName: selected ? "checkmark.circle.fill" : "circle")
                            .foregroundStyle(selected ? Color.blue : Color.secondary)
                            .accessibilityHidden(true)
                        VStack(alignment: .leading, spacing: 4) {
                            Text(mode.title).font(.headline)
                            Text(estimate(route)).font(.subheadline)
                            if route.source == .apple {
                                Text("来自 \(route.source.title)，转向由路线形状推算").font(.caption).foregroundStyle(.secondary)
                            }
                        }
                        Spacer()
                    }
                    .frame(minHeight: 44)
                    .contentShape(Rectangle())
                }
                .buttonStyle(.borderless)
                .accessibilityAddTraits(selected ? .isSelected : [])
            } else if case .failure(let failure)? = comparison.results[mode] {
                VStack(alignment: .leading, spacing: 4) {
                    Text(mode.title).font(.headline)
                    Text(failure.localizedDescription).font(.footnote).foregroundStyle(.secondary)
                }
            }
        }
        if !comparison.available.isEmpty {
            Text(comparison.available.contains { $0.route.source == .apple } ? "OpenStreetMap 路线的用时未计实时路况；Apple 地图路线的用时含路况估计。" : "预计用时未计实时路况。").font(.footnote).foregroundStyle(.secondary)
            NavigationRoutePreview(routes: comparison.available, selected: comparison.selection)
            Button("开始导航") { model.startSelectedRoute() }
                .buttonStyle(.borderedProminent)
                .disabled(comparison.selection == nil || !model.ready || !model.sharing)
        }
    }
}

struct NavigationRoutePreview: View {
    let routes: [NavRouteChoice]
    let selected: NavRoutePreference?
    var body: some View {
        Map(initialPosition: .rect(bounds)) {
            ForEach(ordered) { choice in
                let highlighted = choice.preference == emphasized
                if highlighted {
                    MapPolyline(coordinates: coordinates(choice.route))
                        .stroke(.white, style: StrokeStyle(lineWidth: 9, lineCap: .round, lineJoin: .round))
                }
                MapPolyline(coordinates: coordinates(choice.route))
                    .stroke(highlighted ? Color.blue : Color.gray.opacity(0.55),
                            style: StrokeStyle(lineWidth: highlighted ? 6 : 4, lineCap: .round, lineJoin: .round))
            }
            if let route = ordered.first?.route {
                if let first = route.displayPoints.first { Marker("起点", systemImage: "location.circle", coordinate: coordinate(first)).tint(.blue) }
                if let last = route.displayPoints.last { Marker("终点", systemImage: "flag.checkered", coordinate: coordinate(last)).tint(.purple) }
            }
        }
        .frame(height: 190).clipShape(RoundedRectangle(cornerRadius: 12))
        .accessibilityLabel(routes.count == 2 ? "两条驾车路线预览" : "驾车路线预览")
    }
    private var emphasized: NavRoutePreference? { selected ?? routes.first?.preference }
    private var ordered: [NavRouteChoice] {
        routes.filter { $0.preference != emphasized } + routes.filter { $0.preference == emphasized }
    }
    private func coordinate(_ point: NavCoordinate) -> CLLocationCoordinate2D {
        CLLocationCoordinate2D(latitude: point.latitude, longitude: point.longitude)
    }
    private func coordinates(_ route: NavRoute) -> [CLLocationCoordinate2D] {
        route.displayPoints.map(coordinate)
    }
    private var bounds: MKMapRect {
        var rect = MKMapRect.null
        for choice in routes {
            for c in coordinates(choice.route) {
                let p = MKMapPoint(c)
                rect = rect.union(MKMapRect(x: p.x, y: p.y, width: 1, height: 1))
            }
        }
        return rect.insetBy(dx: -max(150,rect.width * 0.15), dy: -max(150,rect.height * 0.15))
    }
}
