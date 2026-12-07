import Foundation

struct NavCoordinate: Equatable {
    let latitude: Double
    let longitude: Double
    var valid: Bool { latitude.isFinite && longitude.isFinite && abs(latitude) <= 85 && abs(longitude) <= 180 }
    func distance(to p: Self) -> Double {
        let dy = (p.latitude - latitude) * .pi / 180
        let dx = Self.longitudeDelta(p.longitude - longitude) * .pi / 180
        let a = pow(sin(dy / 2), 2) + cos(latitude * .pi / 180) * cos(p.latitude * .pi / 180) * pow(sin(dx / 2), 2)
        return 12_742_000 * asin(min(1, sqrt(max(0, a))))
    }
    static func longitudeDelta(_ v: Double) -> Double { v > 180 ? v - 360 : v < -180 ? v + 360 : v }
    func local(to origin: Self) -> (Double, Double) {
        (Self.longitudeDelta(longitude - origin.longitude) * 111_195 * cos(origin.latitude * .pi / 180), (latitude - origin.latitude) * 111_195)
    }
}
struct NavDestination: Equatable {
    let name: String
    let coordinate: NavCoordinate
}
enum NavRoutePreference: String, CaseIterable {
    case avoidMotorways, standard

    var title: String { self == .avoidMotorways ? "避开高速" : "常规路线" }
}
struct NavStep {
    let index: Int
    let turn: UInt8
    let name: String
    let seconds: Double
}
enum NavRouteSource: Equatable {
    case openStreetMap, apple
    var title: String { self == .apple ? "Apple 地图" : "OpenStreetMap" }
}
/// Provider-neutral step: geometry from the maneuver to the next one.
/// The final step is the arrival (turn 9) with the endpoint as its geometry.
struct NavRawStep {
    let coordinates: [NavCoordinate]
    let turn: UInt8
    let name: String
    let seconds: Double
}
struct NavRoute {
    let points: [NavCoordinate]
    let displayPoints: [NavCoordinate]
    let cumulative: [Double]
    let displayCumulative: [Double]
    let steps: [NavStep]
    let meters: Double
    let seconds: Double
    var source: NavRouteSource = .openStreetMap
    var length: Double { cumulative.last ?? 0 }
    /// A point beyond the upcoming junction for warming the close-turn map.
    func postTurnMapPoint(for guidance: NavGuidance) -> NavCoordinate? {
        guard !guidance.paused, !guidance.offRoute, !guidance.arrived,
              guidance.nextMeters <= 500, guidance.maneuverID > 0 else { return nil }
        let stepIndex = Int(guidance.maneuverID) - 1
        guard steps.indices.contains(stepIndex), steps[stepIndex].turn != 0,
              steps[stepIndex].turn != 9 else { return nil }
        let anchor = steps[stepIndex].index
        guard points.indices.contains(anchor), anchor + 1 < points.count else { return nil }
        var remaining = 40.0
        for i in anchor..<(points.count - 1) {
            let length = points[i].distance(to: points[i + 1])
            if length >= remaining && length > 0 {
                let fraction = remaining / length
                let longitude = points[i].longitude +
                    NavCoordinate.longitudeDelta(points[i + 1].longitude - points[i].longitude) * fraction
                return NavCoordinate(latitude: points[i].latitude + (points[i + 1].latitude - points[i].latitude) * fraction,
                    longitude: longitude > 180 ? longitude - 360 : longitude < -180 ? longitude + 360 : longitude)
            }
            remaining -= length
        }
        return points.last
    }
}
struct NavRouteChoice: Identifiable {
    let preference: NavRoutePreference
    let route: NavRoute
    var id: NavRoutePreference { preference }
}
struct NavRouteComparison {
    let origin: NavCoordinate
    let results: [NavRoutePreference: Result<NavRoute, NavFailure>]
    private(set) var selection: NavRoutePreference?

    var available: [NavRouteChoice] {
        NavRoutePreference.allCases.compactMap { preference in
            guard case .success(let route)? = results[preference] else { return nil }
            return NavRouteChoice(preference: preference, route: route)
        }
    }
    mutating func select(_ preference: NavRoutePreference) {
        if case .success? = results[preference] { selection = preference }
    }
    func chosenRoute(near position: NavCoordinate) -> NavRouteChoice? {
        guard let selection, case .success(let route)? = results[selection], let start = route.points.first,
              position.valid, position.distance(to: origin) <= 150, position.distance(to: start) <= 150 else { return nil }
        return NavRouteChoice(preference: selection, route: route)
    }
}
enum NavFailure: LocalizedError {
    case noSegment, noRoute, noMotorwayFreeRoute, message(String)
    /// The provider answered that no usable route exists, as opposed to a service error.
    var isRouteAnswer: Bool {
        if case .message = self { return false }
        return true
    }
    var errorDescription: String? {
        switch self {
        case .noSegment: return "起点或终点附近没有匹配的驾车道路，请靠近道路或重新选点"
        case .noRoute: return "起点与终点之间找不到可通行的驾车路线"
        case .noMotorwayFreeRoute: return "未找到可确认避开高速的路线，请重新选点，或手动选择常规路线"
        case .message(let message): return message
        }
    }
}

struct NavRouteService {
    static let endpoint = "https://routing.openstreetmap.de/routed-car/route/v1/driving/"
    static let avoidanceEndpoint = "https://valhalla1.openstreetmap.de/route"
    func compare(from: NavCoordinate, to: NavCoordinate) async throws -> NavRouteComparison {
        // Stagger starts across the same provider. The second mode still
        // runs if the first is slow or returns no route.
        async let avoiding = preview(from: from, to: to, preference: .avoidMotorways)
        async let standard = preview(from: from, to: to, preference: .standard, delay: .milliseconds(1100))
        let results = await (avoiding, standard)
        try Task.checkCancellation()
        return NavRouteComparison(origin: from, results: [.avoidMotorways: results.0, .standard: results.1])
    }
    private func preview(from: NavCoordinate, to: NavCoordinate, preference: NavRoutePreference,
                         delay: Duration = .zero) async -> Result<NavRoute, NavFailure> {
        do {
            if delay > .zero { try await Task.sleep(for: delay) }
            return .success(try await route(from: from, to: to, preference: preference))
        } catch {
            return .failure(error as? NavFailure ?? .message("路线服务连接失败，请检查手机网络后重试"))
        }
    }
    typealias Provider = @Sendable (NavCoordinate, NavCoordinate, NavRoutePreference) async throws -> NavRoute
    /// Second routing provider, tried when the OpenStreetMap service fails.
    var fallback: Provider?

    func route(from: NavCoordinate, to: NavCoordinate, preference: NavRoutePreference) async throws -> NavRoute {
        _ = try Self.url(from: from, to: to, preference: preference)  // range check before either provider
        let fallback = fallback.map { provider in { try await provider(from, to, preference) } }
        return try await Self.withFallback({ try await openStreetMapRoute(from: from, to: to, preference: preference) }, fallback)
    }
    /// Uses the fallback after any primary failure except cancellation.
    /// If both fail, a definite "no route here" answer wins over a service
    /// error, so reroute waits for movement instead of retrying; otherwise
    /// the primary's error is kept.
    static func withFallback(_ primary: () async throws -> NavRoute,
                             _ fallback: (() async throws -> NavRoute)?) async throws -> NavRoute {
        do {
            return try await primary()
        } catch {
            guard let fallback, !(error is CancellationError) else { throw error }
            try Task.checkCancellation()
            do {
                return try await fallback()
            } catch let second {
                if second is CancellationError { throw second }
                if let first = error as? NavFailure, first.isRouteAnswer { throw first }
                if let other = second as? NavFailure, other.isRouteAnswer { throw other }
                throw error
            }
        }
    }
    private func openStreetMapRoute(from: NavCoordinate, to: NavCoordinate, preference: NavRoutePreference) async throws -> NavRoute {
        try Task.checkCancellation()
        var request = URLRequest(url: try Self.url(from: from, to: to, preference: preference), timeoutInterval: 30)
        request.setValue("ESP32-OBD-Monitor/1.0 (open-source dashboard)", forHTTPHeaderField: "User-Agent")
        let (data, response) = try await URLSession.shared.data(for: request)
        return try Self.decodeResponse(data, status: (response as? HTTPURLResponse)?.statusCode, preference: preference)
    }
    static func decodeResponse(_ data: Data, status: Int?, preference: NavRoutePreference = .standard) throws -> NavRoute {
        if status == 200 { return try decode(data, preference: preference) }
        if status == 400, data.count <= 16_384,
           let failure = try? JSONDecoder().decode(ServiceError.self, from: data) {
            switch (failure.code, failure.errorCode) {
            case ("NoSegment", _), (nil, 171):
                throw NavFailure.noSegment
            case ("NoRoute", _), (nil, 170), (nil, 441), (nil, 442):
                throw preference == .avoidMotorways ? NavFailure.noMotorwayFreeRoute : NavFailure.noRoute
            default:
                break
            }
        }
        if status == 429 { throw NavFailure.message("路线请求太频繁，请稍后重试") }
        throw NavFailure.message("路线服务暂不可用，请稍后重试")
    }
    static func url(from: NavCoordinate, to: NavCoordinate, preference: NavRoutePreference = .standard) throws -> URL {
        guard from.valid, to.valid, from.distance(to: to) >= 10, from.distance(to: to) <= 500_000 else {
            throw NavFailure.message("请选择距离当前位置 10 米至 500 公里内的目的地")
        }
        if preference == .avoidMotorways {
            let locations: [[String: Any]] = [from, to].map {
                ["lat": $0.latitude, "lon": $0.longitude, "radius": 100, "search_cutoff": 100,
                 "search_filter": ["max_road_class": "trunk"]]
            }
            let payload: [String: Any] = [
                "locations": locations, "costing": "auto", "costing_options": ["auto": ["use_highways": 0, "use_distance": 0,
                                                          "maneuver_penalty": 20, "service_penalty": 30]],
                "alternates": 2,
                "format": "osrm", "shape_format": "geojson", "directions_type": "maneuvers", "units": "kilometers"
            ]
            let json = String(decoding: try JSONSerialization.data(withJSONObject: payload), as: UTF8.self)
            var components = URLComponents(string: avoidanceEndpoint)!
            components.queryItems = [URLQueryItem(name: "json", value: json)]
            guard let url = components.url else { throw NavFailure.message("目的地坐标无效") }
            return url
        }
        let coords = String(format: "%.7f,%.7f;%.7f,%.7f", locale: Locale(identifier: "en_US_POSIX"), from.longitude, from.latitude, to.longitude, to.latitude)
        let escaped = coords.addingPercentEncoding(withAllowedCharacters: CharacterSet(charactersIn: "0123456789.-"))!
        guard let url = URL(string: endpoint + escaped + "?steps=true&overview=false&geometries=geojson&alternatives=false&generate_hints=false&radiuses=100%3B100") else {
            throw NavFailure.message("目的地坐标无效")
        }
        return url
    }
    private struct ServiceError: Decodable {
        let code: String?
        let errorCode: Int?
        enum CodingKeys: String, CodingKey {
            case code
            case errorCode = "error_code"
        }
    }
    private struct Response: Decodable {
        let code: String
        let routes: [Route]?
        let waypoints: [Waypoint]?
        struct Waypoint: Decodable { let distance: Double }
        struct Route: Decodable {
            let distance: Double
            let duration: Double
            let legs: [Leg]
        }
        struct Leg: Decodable { let steps: [Step] }
        struct Step: Decodable {
            let name: String?
            let ref: String?
            let distance: Double?
            let duration: Double
            let geometry: Geometry
            let maneuver: Maneuver
            let intersections: [Intersection]?
        }
        struct Intersection: Decodable { let classes: [String]? }
        struct Geometry: Decodable { let coordinates: [[Double]] }
        struct Maneuver: Decodable {
            let type: String
            let modifier: String?
            let exit: Int?
        }
    }
    static func decode(_ data: Data, preference: NavRoutePreference = .standard) throws -> NavRoute {
        guard data.count <= 4 * 1024 * 1024 else { throw NavFailure.message("路线数据过大，请选择较近目的地") }
        let response = try JSONDecoder().decode(Response.self, from: data)
        guard response.code == "Ok", let routes = response.routes, !routes.isEmpty,
              let waypoints = response.waypoints, waypoints.count == 2,
              waypoints.allSatisfy({ $0.distance.isFinite && $0.distance >= 0 && $0.distance <= 100 }) else {
            throw NavFailure.message("未找到附近可通行的驾车路线")
        }
        if preference == .avoidMotorways {
            let ranked = routes.prefix(3).map { (route: $0, score: surfaceScore($0)) }.sorted {
                ($0.score, $0.route.distance) < ($1.score, $1.route.distance)
            }
            for candidate in ranked {
                if let route = try? decode(candidate.route, preference: preference) { return route }
            }
            throw NavFailure.noMotorwayFreeRoute
        }
        return try decode(routes[0], preference: preference)
    }
    private static func surfaceScore(_ route: Response.Route) -> Double {
        var numberedRoadMeters = 0.0
        var turns = 0
        for step in route.legs.flatMap(\.steps) {
            if step.maneuver.type != "depart", step.maneuver.type != "arrive",
               let modifier = step.maneuver.modifier, modifier != "straight" {
                turns += 1
            }
            if let ref = step.ref, ref.contains(where: \.isNumber),
               let distance = step.distance, distance.isFinite, distance > 0 {
                numberedRoadMeters += distance
            }
        }
        // Road references are an arterial proxy. Keep the preference bounded by travel time.
        let roadBonus = min(route.duration * 0.20, min(numberedRoadMeters, route.distance) * 0.02)
        return route.duration + Double(turns) * 12 - roadBonus
    }
    private static func decode(_ r: Response.Route, preference: NavRoutePreference) throws -> NavRoute {
        guard r.distance.isFinite, r.distance > 0, r.distance <= 1_000_000,
              r.duration.isFinite, r.duration >= 0, r.duration <= 604800, r.legs.count == 1 else {
            throw NavFailure.message("未找到附近可通行的驾车路线")
        }
        let sourceSteps = r.legs.flatMap(\.steps)
        guard sourceSteps.count >= 2, sourceSteps.count <= 2048 else { throw NavFailure.message("路线过于复杂，请分段导航") }
        if preference == .avoidMotorways {
            // Valhalla's preference can still produce a motorway route.
            // Require the road metadata and reject it before sending any geometry.
            for step in sourceSteps where step.maneuver.type != "arrive" {
                guard let intersections = step.intersections, !intersections.isEmpty,
                      !intersections.contains(where: {
                          $0.classes?.contains(where: { $0 == "motorway" || $0 == "motorway_link" }) == true
                      }) else { throw NavFailure.noMotorwayFreeRoute }
            }
        }
        guard sourceSteps.last?.maneuver.type == "arrive" else { throw NavFailure.message("路线终点无效，请重新选择") }
        let raw = try sourceSteps.map { step -> NavRawStep in
            guard step.geometry.coordinates.allSatisfy({ $0.count >= 2 }) else { throw NavFailure.message("路线坐标无效") }
            return NavRawStep(coordinates: step.geometry.coordinates.map { NavCoordinate(latitude: $0[1], longitude: $0[0]) },
                              turn: turn(step.maneuver.type, step.maneuver.modifier), name: step.name ?? "", seconds: step.duration)
        }
        return try build(raw, meters: r.distance, seconds: r.duration)
    }
    /// Shared by every provider: joins step geometry, anchors steps, and
    /// simplifies the polyline sent to the round display.
    static func build(_ sourceSteps: [NavRawStep], meters: Double, seconds: Double,
                      source: NavRouteSource = .openStreetMap) throws -> NavRoute {
        guard sourceSteps.count >= 2, sourceSteps.count <= 2048 else { throw NavFailure.message("路线过于复杂，请分段导航") }
        var points: [NavCoordinate] = [], steps: [NavStep] = []
        for step in sourceSteps {
            guard !step.coordinates.isEmpty, step.seconds.isFinite, step.seconds >= 0 else { throw NavFailure.message("路线数据不完整") }
            let start = max(0, points.count - 1)
            for p in step.coordinates {
                guard p.valid else { throw NavFailure.message("路线坐标无效") }
                if let last = points.last, last.distance(to: p) > 5000 { throw NavFailure.message("路线存在断点，请重新规划") }
                if points.last != p { points.append(p) }
                guard points.count <= 30_000 else { throw NavFailure.message("路线过长，请分段导航") }
            }
            steps.append(NavStep(index: start, turn: step.turn, name: String(step.name.prefix(80)), seconds: step.seconds))
        }
        guard points.count >= 2, points.first != points.last, sourceSteps.last?.turn == 9 else {
            throw NavFailure.message("路线终点无效，请重新选择")
        }
        // Arrival's single coordinate belongs to the actual endpoint.
        steps[steps.count - 1] = NavStep(index: points.count - 1, turn: 9, name: steps.last!.name, seconds: 0)
        var cumulative: [Double] = [0]
        for i in 1..<points.count { cumulative.append(cumulative.last! + points[i - 1].distance(to: points[i])) }
        let protected = Set(steps.map(\.index)).union([0, points.count - 1])
        var display = simplifiedIndices(points, protected: protected, tolerance: 3)
        if display.count > 2048 { display = simplifiedIndices(points, protected: protected, tolerance: 8) }
        guard display.count <= 2048 else { throw NavFailure.message("圆盘路线容量不足，请分段导航") }
        return NavRoute(points: points, displayPoints: display.map { points[$0] }, cumulative: cumulative,
                        displayCumulative: display.map { cumulative[$0] }, steps: steps, meters: meters, seconds: seconds, source: source)
    }
    /// Turn code from geometry alone, for providers without maneuver types.
    /// Bearings are measured about 20 m before and after the junction.
    static func geometricTurn(incoming: NavCoordinate, junction: NavCoordinate, outgoing: NavCoordinate) -> UInt8 {
        func bearing(_ a: NavCoordinate, _ b: NavCoordinate) -> Double {
            let (x, y) = b.local(to: a); return atan2(x, y) * 180 / .pi
        }
        guard incoming.distance(to: junction) > 1, junction.distance(to: outgoing) > 1 else { return 0 }
        let delta = (bearing(junction, outgoing) - bearing(incoming, junction) + 540).truncatingRemainder(dividingBy: 360) - 180
        let size = abs(delta), right = delta > 0
        switch size {
        case ..<20: return 0
        case ..<45: return right ? 4 : 3
        case ..<135: return right ? 2 : 1
        case ..<170: return right ? 6 : 5
        default: return 7
        }
    }
    /// Steps as (geometry, instruction, metres). Travel time is shared out by
    /// distance; an arrival step is appended at the final coordinate.
    static func geometricSteps(_ steps: [([NavCoordinate], String, Double)], meters: Double, seconds: Double) -> [NavRawStep] {
        var raw: [NavRawStep] = [], travelled: [NavCoordinate] = []
        for (coordinates, instruction, distance) in steps where !coordinates.isEmpty {
            // A zero-length step (Apple's depart) would put a second anchor on
            // the same point and hide the real upcoming maneuver.
            guard zip(coordinates, coordinates.dropFirst()).contains(where: { $0.distance(to: $1) >= 1 }) else { continue }
            var turn: UInt8 = 0
            if !raw.isEmpty, let junction = coordinates.first,
               let before = point(along: travelled, meters: 20, fromEnd: true),
               let after = point(along: coordinates, meters: 20) {
                turn = geometricTurn(incoming: before, junction: junction, outgoing: after)
            }
            let share = meters > 0 && distance.isFinite ? max(0, distance) / meters : 0
            raw.append(NavRawStep(coordinates: coordinates, turn: turn, name: instruction, seconds: seconds * share))
            travelled += coordinates
        }
        if let end = travelled.last { raw.append(NavRawStep(coordinates: [end], turn: 9, name: "", seconds: 0)) }
        return raw
    }

    /// The point `meters` along `points` from the start (or the end, backwards).
    static func point(along points: [NavCoordinate], meters: Double, fromEnd: Bool = false) -> NavCoordinate? {
        let path = fromEnd ? Array(points.reversed()) : points
        guard var previous = path.first else { return nil }
        var remaining = meters
        for p in path.dropFirst() {
            let length = previous.distance(to: p)
            if length >= remaining, length > 0 {
                let f = remaining / length
                return NavCoordinate(latitude: previous.latitude + (p.latitude - previous.latitude) * f,
                                     longitude: previous.longitude + NavCoordinate.longitudeDelta(p.longitude - previous.longitude) * f)
            }
            remaining -= length; previous = p
        }
        return path.last
    }
    static func turn(_ type: String, _ modifier: String?) -> UInt8 {
        if type == "arrive" { return 9 }
        if type.contains("roundabout") || type == "rotary" || type == "exit rotary" { return 8 }
        if modifier == "uturn" { return 7 }
        if type == "merge" { return 10 }
        if type == "off ramp" || type == "on ramp" { return modifier?.contains("left") == true ? 11 : 12 }
        switch modifier {
        case "left": return 1
        case "right": return 2
        case "slight left": return 3
        case "slight right": return 4
        case "sharp left": return 5
        case "sharp right": return 6
        default: return 0
        }
    }
    static func simplifiedIndices(_ p: [NavCoordinate], protected: Set<Int>, tolerance: Double) -> [Int] {
        guard p.count > 2 else { return Array(p.indices) }
        let boundaries = protected.sorted();var keep = protected;var checked = 0
        var stack: [(Int, Int)] = zip(boundaries, boundaries.dropFirst()).map { ($0, $1) }
        while let (a, b) = stack.popLast() {
            guard b > a + 1 else { continue }
            let (bx, by) = p[b].local(to: p[a]);let square = bx * bx + by * by
            var best = tolerance * tolerance, chosen: Int?
            for i in (a + 1)..<b {
                checked += 1;if checked > 2_000_000 { return Array(p.indices) }
                let (x, y) = p[i].local(to: p[a]);let t = square > 0 ? min(1, max(0, (x * bx + y * by) / square)) : 0
                let d = pow(x - t * bx, 2) + pow(y - t * by, 2)
                if d > best { best = d;chosen = i }
            }
            if let i = chosen { keep.insert(i);stack.append((a, i));stack.append((i, b)) }
        }
        return keep.sorted()
    }
}

struct NavRouteCut: Equatable {
    let segment: UInt16
    let fraction: UInt16

    init(progress: Double, cumulative: [Double]) {
        var lo = 0, hi = cumulative.count - 1
        while hi - lo > 1 {
            let mid = (lo + hi) / 2
            if cumulative[mid] <= progress { lo = mid } else { hi = mid }
        }
        let length = cumulative[hi] - cumulative[lo]
        let portion = length > 0 ? (progress - cumulative[lo]) / length : 0
        segment = UInt16(lo)
        fraction = UInt16((min(1, max(0, portion)) * 4095).rounded())
    }
}

struct NavRerouteRetry {
    private var nextRequest = -Double.infinity
    private var delay: Double = 5
    private var unmatchedOrigin: NavCoordinate?
    private var replacementOrigin: NavCoordinate?
    private var replacementNotBefore = -Double.infinity
    private var lastReplacement = -Double.infinity
    private var rapidReplacements = 0
    private var stableSince: Double?
    private var lastMatched: Double?

    func waitingForMovement(at fix: MapLocationSample) -> Bool {
        let position = NavCoordinate(latitude: fix.latitude, longitude: fix.longitude)
        let distance = max(30, fix.accuracy * 2)
        if let unmatchedOrigin, position.distance(to: unmatchedOrigin) < distance { return true }
        if let replacementOrigin, position.distance(to: replacementOrigin) < distance { return true }
        return false
    }
    func cooldownRemaining(at uptime: Double) -> Double { max(0, max(nextRequest, replacementNotBefore)-uptime) }
    mutating func startIfDue(at uptime: Double, guidance: NavGuidance, fix: MapLocationSample) -> Bool {
        guard guidance.offRoute, !guidance.paused, !guidance.arrived, uptime >= nextRequest,
              uptime >= replacementNotBefore, !waitingForMovement(at: fix) else { return false }
        unmatchedOrigin = nil
        replacementOrigin = nil; stableSince = nil
        nextRequest = uptime + delay
        return true
    }

    mutating func failed(at uptime: Double) {
        nextRequest = max(nextRequest, uptime + delay)
        delay = min(30, delay * 2)
    }

    mutating func waitForMovement(from origin: NavCoordinate, at uptime: Double) {
        unmatchedOrigin = origin
        failed(at: uptime)
    }
    mutating func matched(at uptime: Double) {
        unmatchedOrigin = nil
        nextRequest = min(nextRequest, uptime + 5)
        delay = 5
        if stableSince == nil || uptime - (lastMatched ?? uptime) > 3 { stableSince = uptime }
        lastMatched = uptime
        if uptime - (stableSince ?? uptime) >= 30 {
            rapidReplacements = 0; lastReplacement = -.infinity
        }
    }
    mutating func uncertain() { stableSince = nil; lastMatched = nil }
    /// Success protection is independent of HTTP retry backoff and cannot be
    /// shortened by the next good GPS observation.
    mutating func replacementAccepted(at uptime: Double, fix: MapLocationSample) {
        rapidReplacements = uptime - lastReplacement < 60 ? min(2, rapidReplacements + 1) : 0
        lastReplacement = uptime; stableSince = uptime
        lastMatched = uptime
        replacementNotBefore = uptime + [20.0, 40, 60][rapidReplacements]
        replacementOrigin = NavCoordinate(latitude: fix.latitude, longitude: fix.longitude)
        unmatchedOrigin = nil; delay = 5
    }
}

struct NavGuidance {
    var turn: UInt8 = 0
    var nextMeters: Double = 0
    var remainingMeters: Double = 0
    var remainingSeconds: Double = 0
    var offRoute = false
    var arrived = false
    var paused = true
    var waitingToJoin = false
    var approachMeters: Double?
    var road = ""
    var cut: NavRouteCut?
    // Stable within a route step. Tokens wrap only after 4095 distinct steps.
    var maneuverID: UInt16 = 0
}
struct NavMatchHealth {
    var nearestMeters: Double?
    var headingDifference: Double?
    var reason = "not-started"
}
struct NavProgressTracker {
    private(set) var progress: Double = 0
    private var lastTimestamp: Date?
    private var offSince: Date?
    private var offCount = 0
    private var rejoinCount = 0
    private var hasMatchedRoad = false
    private var arrivalCount = 0
    private var initialUnmatchedPoint: NavCoordinate?
    private var deviationGraceUntil: Date?
    private(set) var guidance: NavGuidance
    private(set) var health = NavMatchHealth()

    init(waitForInitialRoad: Bool = false, deviationGraceUntil: Date? = nil) {
        guidance = NavGuidance(waitingToJoin: waitForInitialRoad)
        self.deviationGraceUntil = deviationGraceUntil
    }

    mutating func update(_ sample: MapLocationSample, route: NavRoute, now: Date, initialForwardLimit: Double = 250) -> NavGuidance {
        guard sample.valid(at: now), sample.accuracy <= 35 else {
            health = NavMatchHealth(reason: sample.valid(at: now) ? "navigation-accuracy" : "source-invalid")
            guidance.paused = true; return guidance
        }
        guard lastTimestamp == nil || sample.timestamp > lastTimestamp! else { return guidance }
        let elapsed = lastTimestamp.map { max(0, min(60, sample.timestamp.timeIntervalSince($0))) } ?? 0
        let maxForward = lastTimestamp == nil || guidance.waitingToJoin ? initialForwardLimit : max(100, max(0, sample.speed) * elapsed + sample.accuracy * 3)
        let point = NavCoordinate(latitude: sample.latitude, longitude: sample.longitude)
        let limit = max(18, sample.accuracy * 1.25)
        var best: (score: Double, progress: Double)?
        var nearest = Double.infinity, nearestHeading: Double?, headingRejected = false
        for i in 0..<(route.points.count - 1) {
            if route.cumulative[i] > progress + maxForward { break }
            if route.cumulative[i + 1] < progress - 50 { continue }
            let (ax, ay) = route.points[i].local(to: point), (bx, by) = route.points[i + 1].local(to: point)
            let dx = bx - ax, dy = by - ay, square = dx * dx + dy * dy
            guard square > 0.001 else { continue }
            let t = min(1, max(0, -(ax * dx + ay * dy) / square))
            let d = hypot(ax + t * dx, ay + t * dy)
            let pos = route.cumulative[i] + t * (route.cumulative[i + 1] - route.cumulative[i])
            if d < nearest { nearest = d; nearestHeading = nil }
            guard d <= limit, pos >= progress - 50, pos <= progress + maxForward else { continue }
            var penalty = max(0, abs(pos - progress) - maxForward / 2) * 0.05
            if sample.speed >= 3, sample.course >= 0, sample.course < 360 {
                let heading = atan2(dx, dy) * 180 / .pi
                let delta = abs((heading - sample.course + 540).truncatingRemainder(dividingBy: 360) - 180)
                if d <= nearest { nearestHeading = delta }
                if delta > 110 { headingRejected = true; continue }
                penalty += delta / 180 * 30
            }
            if best == nil || d + penalty < best!.score { best = (d + penalty, pos) }
        }
        health = NavMatchHealth(nearestMeters: nearest.isFinite ? nearest : nil, headingDifference: nearestHeading,
                                reason: best != nil ? "matched" : headingRejected ? "heading" : nearest > limit ? "distance" : "progress")
        if guidance.waitingToJoin && best == nil {
            if initialUnmatchedPoint == nil { initialUnmatchedPoint = point }
            if let initialUnmatchedPoint, point.distance(to: initialUnmatchedPoint) < max(30, sample.accuracy * 2) {
                lastTimestamp = sample.timestamp
                guidance.approachMeters = point.distance(to: route.points[0])
                return guidance
            }
        }
        // A single match at an intersection or parallel road must not
        // cancel an in-flight reroute after the deviation was confirmed.
        var offRoute = guidance.offRoute
        if elapsed > 8 { rejoinCount = 0 }
        if let best {
            rejoinCount += 1
            if !offRoute || rejoinCount >= 2 {
                progress = max(progress, best.progress)
                hasMatchedRoad = true
                offCount = 0; offSince = nil; rejoinCount = 0
                offRoute = false
            }
        } else {
            rejoinCount = 0
            if !offRoute && elapsed > 8 { offCount = 0; offSince = nil }
            if !offRoute, let until = deviationGraceUntil, sample.timestamp < until {
                offCount = 0; offSince = nil
            } else if !offRoute {
                offCount += 1
                if offSince == nil { offSince = sample.timestamp }
                offRoute = offCount >= 3 && sample.timestamp.timeIntervalSince(offSince ?? sample.timestamp) >= 7
            }
        }
        lastTimestamp = sample.timestamp
        let remaining = max(0, route.length - progress)
        let nearEnd = remaining < 25 && point.distance(to: route.points.last!) < 25 && sample.accuracy <= 25 && !offRoute && best != nil
        arrivalCount = nearEnd ? arrivalCount + 1 : 0
        let stepIndex = route.steps.indices.dropFirst().first { route.cumulative[route.steps[$0].index] > progress - 5 } ?? route.steps.count - 1
        let step = route.steps[stepIndex]
        guidance = NavGuidance(turn: step.turn, nextMeters: max(0, route.cumulative[step.index] - progress),
                               remainingMeters: remaining * route.meters / max(1, route.length),
                               remainingSeconds: route.seconds * remaining / max(1, route.length),
                               offRoute: offRoute, arrived: arrivalCount >= 2, paused: (!offRoute && !hasMatchedRoad) || rejoinCount == 1, road: step.name,
                               cut: NavRouteCut(progress: progress, cumulative: route.displayCumulative),
                               maneuverID: UInt16(stepIndex % 4095 + 1))
        return guidance
    }
}

/// One acknowledged navigation frame at a time; GPS is scheduled separately first.
struct NavTransfer {
    private(set) var generation: UInt64 = 0
    private(set) var frames: [Data] = []
    private(set) var index = 0
    private var retried = false
    private(set) var failed = false
    var progress: Double { failed || frames.isEmpty ? 1 : Double(index) / Double(frames.count) }
    var next: Data? { !failed && index < frames.count ? frames[index] : nil }

    mutating func replace(_ frames: [Data]) {
        generation &+= 1
        self.frames = frames
        index = 0; retried = false; failed = false
    }
    mutating func acknowledge(generation expected: UInt64) {
        if expected == generation && !failed && index < frames.count { index += 1 }
    }
    mutating func retryAfterWriteError() {
        if retried { failed = true; return }
        generation &+= 1
        index = 0; retried = true
    }
}
enum NavWire {
    static func frame(_ op: UInt8, route: UInt16 = 0) -> Data {
        var d = Data(repeating: 0, count: 20);d[0] = 0x4e;d[1] = op;put(route, at: 2, into: &d);return d
    }
    static func put<T: FixedWidthInteger>(_ value: T, at offset: Int, into data: inout Data) {
        var v = value.littleEndian;withUnsafeBytes(of: &v) { data.replaceSubrange(offset..<(offset + $0.count), with: $0) }
    }
    static func upload(_ route: NavRoute, id: UInt16, surfaceOnly: Bool = false) -> [Data] {
        precondition(id != 0 && (2...2048).contains(route.displayPoints.count))
        var bytes = Data()
        for p in route.displayPoints {
            var v = Int32((p.latitude * 1e7).rounded()).littleEndian;withUnsafeBytes(of: &v) { bytes.append(contentsOf: $0) }
            v = Int32((p.longitude * 1e7).rounded()).littleEndian;withUnsafeBytes(of: &v) { bytes.append(contentsOf: $0) }
        }
        let hash = bytes.reduce(UInt32(2166136261)) { ($0 ^ UInt32($1)) &* 16777619 }
        var begin = frame(1, route: id)
        put(UInt16(route.displayPoints.count), at: 4, into: &begin);put(UInt32(route.meters.rounded()), at: 6, into: &begin)
        put(UInt32(route.seconds.rounded()), at: 10, into: &begin);put(hash, at: 14, into: &begin)
        begin[18] = surfaceOnly ? 1 : 0
        var packets = [frame(0, route: 1), begin]
        for i in stride(from: 0, to: route.displayPoints.count, by: 2) {
            var data = frame(2, route: UInt16(i));let n = min(16, bytes.count - i * 8)
            data.replaceSubrange(4..<(4 + n), with: bytes[(i * 8)..<(i * 8 + n)]);packets.append(data)
        }
        packets.append(frame(3, route: id));return packets
    }
    static func guidance(_ guide: NavGuidance, id: UInt16, sequence: UInt16, version: UInt8 = 1) -> Data {
        let approach = version >= 3 && guide.waitingToJoin ? guide.approachMeters : nil
        let cut = version >= 2 && approach == nil ? guide.cut : nil
        let numbered = version >= 4 && (1...4095).contains(guide.maneuverID)
        var d = frame(numbered ? 7 : cut == nil ? 4 : 6, route: id);put(sequence, at: 4, into: &d)
        // N3 reports distance to the starting point while paused before joining.
        d[6] = 1 | (guide.offRoute ? 2 : 0) | (guide.arrived ? 4 : 0) | (guide.paused ? 8 : 0) | (approach != nil ? 16 : 0) | (numbered && cut != nil ? 32 : 0)
        d[7] = guide.turn
        func bounded(_ value: Double) -> UInt32 { UInt32(min(1_000_000, max(0, value.isFinite ? value.rounded() : 0))) }
        // N2 uses the unused upper bits of the two distance fields for an
        // index into the transmitted polyline and a fraction of that segment.
        put(bounded(approach ?? guide.nextMeters) | (UInt32(cut?.fraction ?? 0) << 20), at: 8, into: &d)
        put(bounded(guide.remainingMeters) | (UInt32(cut?.segment ?? 0) << 20), at: 12, into: &d)
        put(min(604800, bounded(guide.remainingSeconds)) | (numbered ? UInt32(guide.maneuverID) << 20 : 0), at: 16, into: &d);return d
    }
}
