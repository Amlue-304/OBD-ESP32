import Foundation
import MapKit

/// Apple Maps routing (MKDirections), used when the OpenStreetMap service fails.
/// MapKit gives no maneuver types, so turn arrows come from the route geometry.
enum NavAppleRouteService {
    static let route: NavRouteService.Provider = { from, to, preference in
        try await directions(from: from, to: to, preference: preference)
    }

    @MainActor
    private static func directions(from: NavCoordinate, to: NavCoordinate,
                                   preference: NavRoutePreference) async throws -> NavRoute {
        try Task.checkCancellation()
        let request = MKDirections.Request()
        request.source = MKMapItem(placemark: MKPlacemark(coordinate: coordinate(from)))
        request.destination = MKMapItem(placemark: MKPlacemark(coordinate: coordinate(to)))
        request.transportType = .automobile
        request.departureDate = Date()
        if preference == .avoidMotorways {
            request.highwayPreference = .avoid
            request.requestsAlternateRoutes = true
        }
        let directions = MKDirections(request: request)
        let response: MKDirections.Response
        do {
            response = try await withTaskCancellationHandler {
                try await directions.calculate()
            } onCancel: {
                Task { @MainActor in directions.cancel() }
            }
        } catch let error as MKError {
            switch error.code {
            case .directionsNotFound:
                throw preference == .avoidMotorways ? NavFailure.noMotorwayFreeRoute : NavFailure.noRoute
            case .loadingThrottled:
                throw NavFailure.message("路线请求太频繁，请稍后重试")
            default:
                throw NavFailure.message("Apple 地图路线服务暂不可用，请稍后重试")
            }
        }
        try Task.checkCancellation()
        let candidates = preference == .avoidMotorways ? response.routes.filter { !$0.hasHighways } : response.routes
        guard let chosen = candidates.first else {
            throw preference == .avoidMotorways ? NavFailure.noMotorwayFreeRoute : NavFailure.noRoute
        }
        return try convert(chosen)
    }

    private static func convert(_ route: MKRoute) throws -> NavRoute {
        guard route.distance.isFinite, route.distance > 0, route.distance <= 1_000_000,
              route.expectedTravelTime.isFinite, route.expectedTravelTime >= 0, route.expectedTravelTime <= 604_800 else {
            throw NavFailure.message("未找到附近可通行的驾车路线")
        }
        let source = route.steps.map { (coordinates(of: $0.polyline), $0.instructions, $0.distance) }
        return try NavRouteService.build(NavRouteService.geometricSteps(source, meters: route.distance, seconds: route.expectedTravelTime),
                                         meters: route.distance, seconds: route.expectedTravelTime, source: .apple)
    }

    private static func coordinates(of polyline: MKPolyline) -> [NavCoordinate] {
        var buffer = [CLLocationCoordinate2D](repeating: kCLLocationCoordinate2DInvalid, count: polyline.pointCount)
        polyline.getCoordinates(&buffer, range: NSRange(location: 0, length: polyline.pointCount))
        return buffer.map { NavCoordinate(latitude: $0.latitude, longitude: $0.longitude) }
    }
    private static func coordinate(_ p: NavCoordinate) -> CLLocationCoordinate2D {
        CLLocationCoordinate2D(latitude: p.latitude, longitude: p.longitude)
    }
}

extension NavRouteService {
    /// OpenStreetMap routing with Apple Maps as the fallback.
    static var app: NavRouteService { NavRouteService(fallback: NavAppleRouteService.route) }
}
