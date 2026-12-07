import SwiftUI
import UIKit

@main
struct OBDMonitorApp: App {
    @UIApplicationDelegateAdaptor(InstrumentAppDelegate.self) private var appDelegate
    @StateObject private var connection: OBDConnection
    @Environment(\.scenePhase) private var scenePhase

    init() {
        let model = OBDConnection()
        #if DEBUG
        // Explicit development launch arguments; never override a normal launch.
        let arguments = ProcessInfo.processInfo.arguments
        func argument(_ key: String) -> String? {
            guard let index = arguments.firstIndex(of: key), index + 1 < arguments.count else { return nil }
            return arguments[index + 1]
        }
        if let raw = argument("--style"), let style = InstrumentStyle(rawValue: raw) {
            UserDefaults.standard.set(style.rawValue, forKey: InstrumentStyle.preferenceKey)
        }
        if let raw = argument("--car"), let car = SportCar(rawValue: raw), car != .custom {
            UserDefaults.standard.set(car.rawValue, forKey: "sport.appearance.car")
        }
        if let degrees = argument("--car-yaw").flatMap(Double.init), degrees.isFinite {
            UserDefaults.standard.set(min(max(degrees, -180), 180) * .pi / 180, forKey: "sport.3d.yaw")
        }
        for (argumentKey, preferenceKey) in [("--car-headlights", "sport.3d.headlights"),
                                              ("--car-brakes", "sport.3d.brakePreview")] {
            if let value = argument(argumentKey), ["on", "off"].contains(value) {
                UserDefaults.standard.set(value == "on", forKey: preferenceKey)
            }
        }
        if arguments.contains("--demo") {
            let metrics = argument("--demo-metrics").map { raw in
                Set(raw.split(separator: ",").compactMap { VehicleMetric(rawValue: String($0)) })
            } ?? Set(VehicleMetric.allCases)
            model.startDemo(at: argument("--demo-speed").flatMap(Int.init), metrics: metrics)
        }
        #endif
        _connection = StateObject(wrappedValue: model)
    }

    var body: some Scene {
        WindowGroup {
            AppRootView(connection: connection)
                .preferredColorScheme(.dark)
                .onChange(of: connection.isMonitoring, initial: true) { _, active in
                    UIApplication.shared.isIdleTimerDisabled = active
                }
                .onChange(of: scenePhase) { _, phase in
                    if phase == .background {
                        connection.pause()
                        UIApplication.shared.isIdleTimerDisabled = false
                    }
                }
        }
    }
}

final class InstrumentAppDelegate: NSObject, UIApplicationDelegate {
    func application(_ application: UIApplication,
                     supportedInterfaceOrientationsFor window: UIWindow?) -> UIInterfaceOrientationMask {
        InstrumentOrientation.currentMask
    }
}

enum InstrumentOrientation {
    @MainActor private(set) static var currentMask: UIInterfaceOrientationMask = .allButUpsideDown
    @MainActor static func apply(_ style: InstrumentStyle?) {
        let mask: UIInterfaceOrientationMask = style?.prefersLandscape == true ? .landscape : .allButUpsideDown
        currentMask = mask
        for scene in UIApplication.shared.connectedScenes.compactMap({ $0 as? UIWindowScene }) {
            guard scene.activationState == .foregroundActive || scene.activationState == .foregroundInactive else { continue }
            for window in scene.windows {
                window.rootViewController?.setNeedsUpdateOfSupportedInterfaceOrientations()
            }
            scene.requestGeometryUpdate(.iOS(interfaceOrientations: mask))
        }
    }
}
