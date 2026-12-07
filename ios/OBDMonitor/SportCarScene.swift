import SwiftUI
import SceneKit

/// Bundled owner-colour F56 model. Wheel speed and brake indication are visual
/// estimates; lamp materials retain their source texture masks.
struct SportCarScene: UIViewRepresentable {
    let speed: Double?
    let sampleTime: Double?
    let brightness: Double
    let headlights: Bool
    let brakePreview: Bool
    let interactive: Bool
    let pitch: Double

    func makeCoordinator() -> Coordinator { Coordinator() }
    func makeUIView(context: Context) -> SCNView {
        let view = SCNView(frame: .zero)
        view.backgroundColor = .clear
        view.isOpaque = false
        view.antialiasingMode = .multisampling4X
        view.preferredFramesPerSecond = 30
        view.scene = context.coordinator.model.scene
        view.pointOfView = context.coordinator.model.camera
        view.autoenablesDefaultLighting = false
        view.isPlaying = true
        view.isAccessibilityElement = true
        view.accessibilityIdentifier = "sport-3d-model"
        view.accessibilityLabel = "深蓝运动车展台，自动水平旋转，左右滑动加速或反转，双击恢复匀速"
        if let message = context.coordinator.model.loadError {
            let label = UILabel()
            label.text = message
            label.textColor = .white
            label.font = .systemFont(ofSize: 12)
            label.numberOfLines = 0
            label.translatesAutoresizingMaskIntoConstraints = false
            view.addSubview(label)
            NSLayoutConstraint.activate([label.centerXAnchor.constraint(equalTo: view.centerXAnchor),
                                         label.centerYAnchor.constraint(equalTo: view.centerYAnchor),
                                         label.widthAnchor.constraint(lessThanOrEqualTo: view.widthAnchor, multiplier: 0.9)])
        }
        let pan = UIPanGestureRecognizer(target: context.coordinator, action: #selector(Coordinator.pan(_:)))
        pan.maximumNumberOfTouches = 1
        view.addGestureRecognizer(pan)
        let reset = UITapGestureRecognizer(target: context.coordinator, action: #selector(Coordinator.resetView))
        reset.numberOfTapsRequired = 2
        view.addGestureRecognizer(reset)
        context.coordinator.start()
        return view
    }
    func updateUIView(_ view: SCNView, context: Context) {
        let c = context.coordinator
        c.motion.receive(speed: speed, time: sampleTime ?? .nan)
        c.model.setBrightness(brightness)
        c.model.setPitch(pitch)
        c.setInteractive(interactive)
        c.headlights = headlights
        c.brakePreview = brakePreview
        view.gestureRecognizers?.forEach { $0.isEnabled = interactive }
    }
    static func dismantleUIView(_ view: SCNView, coordinator: Coordinator) {
        coordinator.stop()
        view.isPlaying = false
        view.scene = nil
    }

    final class Coordinator: NSObject {
        fileprivate let model = SportSceneModel()
        var motion = SportCarMotion()
        var headlights = true
        var brakePreview = false
        private var displayLink: CADisplayLink?
        private var previousTime: Double?
        private var turntable = SportTurntable()
        private var interactive = true
        private var dragging = false
        #if DEBUG
        // Reproducible on/off lamp inspection without a moving showcase.
        private let previewPaused = ProcessInfo.processInfo.arguments.contains("--car-preview-paused")
        #else
        private let previewPaused = false
        #endif

        func setInteractive(_ value: Bool) {
            interactive = value
            if !value { dragging = false }
        }
        func start() {
            let link = CADisplayLink(target: WeakTick(self), selector: #selector(WeakTick.tick(_:)))
            link.preferredFrameRateRange = CAFrameRateRange(minimum: 15, maximum: 30, preferred: 30)
            link.add(to: .main, forMode: .common)
            displayLink = link
        }
        func stop() { displayLink?.invalidate(); displayLink = nil; previousTime = nil }
        deinit { displayLink?.invalidate() }
        fileprivate func tick(_ link: CADisplayLink) {
            let now = ProcessInfo.processInfo.systemUptime
            let dt = previousTime.map { now - $0 } ?? 0
            motion.advance(dt: dt, time: now)
            // Pause the showcase while positioning/scaling the entire car.
            if interactive && !previewPaused {
                turntable.advance(dt: dt, dragging: dragging)
                model.rotateVehicle(turntable.angle)
            }
            previousTime = now
            model.apply(wheelAngle: motion.wheelAngle, headlights: headlights, braking: brakePreview || motion.braking)
        }
        @objc func pan(_ gesture: UIPanGestureRecognizer) {
            switch gesture.state {
            case .began, .changed:
                let velocity = gesture.velocity(in: gesture.view)
                guard abs(velocity.x) > abs(velocity.y) else { return }
                dragging = true
                turntable.swipe(velocity: Double(velocity.x), width: Double(gesture.view?.bounds.width ?? 0))
            case .ended, .cancelled, .failed:
                dragging = false
            default: break
            }
        }
        @objc func resetView() {
            turntable.restoreSpeed()
        }
    }
    private final class WeakTick: NSObject {
        weak var owner: Coordinator?
        init(_ owner: Coordinator) { self.owner = owner }
        @objc func tick(_ link: CADisplayLink) { owner?.tick(link) }
    }
}

private final class SportSceneModel {
    let scene = SCNScene()
    let camera = SCNNode()
    private(set) var loadError: String?
    private let keyLight = SCNLight()
    private let fillLight = SCNLight()
    private let ambientLight = SCNLight()
    private let turntableNode = SCNNode()
    private var wheels: [SCNNode] = []
    private var headMaterials: [SCNMaterial] = []
    private var tailMaterials: [SCNMaterial] = []
    private var lastPitch: Double?
    private let cameraYaw = SportOrbit.normalizedYaw(UserDefaults.standard.object(forKey: "sport.3d.yaw") as? Double ?? SportOrbit.defaultYaw)
    private var lastBrightness: Double?
    private var lastAngle: Double?
    private var lastHeadlights: Bool?
    private var lastBraking: Bool?

    init() {
        camera.camera = SCNCamera()
        camera.camera?.usesOrthographicProjection = true
        camera.camera?.orthographicScale = 1.25
        camera.camera?.zNear = 0.1
        camera.camera?.zFar = 50
        camera.camera?.wantsHDR = true
        camera.camera?.wantsExposureAdaptation = false
        camera.camera?.exposureOffset = 2.0
        camera.camera?.bloomIntensity = 0.06
        camera.camera?.bloomThreshold = 1.5
        scene.rootNode.addChildNode(camera)
        // Fixed horizontal viewpoint; only the inline slider changes elevation.
        setPitch(10 * .pi / 180)
        scene.rootNode.addChildNode(turntableNode)
        addContactShadow()
        light(keyLight, at: SCNVector3(-3, 6, -4))
        light(fillLight, at: SCNVector3(4, 3, 3))
        ambientLight.type = .ambient
        let node = SCNNode(); node.light = ambientLight; scene.rootNode.addChildNode(node)
        scene.lightingEnvironment.contents = Self.studioEnvironment()
        do {
            guard let url = Bundle.main.url(forResource: "SportOwner", withExtension: "usdz", subdirectory: "Models") else {
                throw CocoaError(.fileNoSuchFile)
            }
            let source = try SCNScene(url: url, options: [.checkConsistency: true])
            let vehicle = source.rootNode.clone()
            vehicle.name = "Sport_Owner_Root"
            // Blender: X lateral, Z up, front -Y. Native: Y up, front -Z.
            // This proper rotation also reverses X; wheel pivots retain local X.
            vehicle.simdTransform = simd_float4x4(columns: (
                SIMD4<Float>(-1, 0, 0, 0), SIMD4<Float>(0, 0, 1, 0),
                SIMD4<Float>(0, 1, 0, 0), SIMD4<Float>(0, 0, 0, 1)))
            let names = ["Wheel_FL", "Wheel_FR", "Wheel_RL", "Wheel_RR"]
            wheels = names.compactMap { vehicle.childNode(withName: $0, recursively: true) }
            var seen = Set<ObjectIdentifier>()
            vehicle.enumerateChildNodes { node, _ in
                for mat in node.geometry?.materials ?? [] where seen.insert(ObjectIdentifier(mat)).inserted {
                    refineFinish(mat)
                    if mat.name == "Lamp_Head" { headMaterials.append(mat) }
                    if mat.name == "Lamp_Brake" {
                        tailMaterials.append(mat)
                    }
                }
            }
            guard wheels.count == 4, !headMaterials.isEmpty, !tailMaterials.isEmpty else {
                throw CocoaError(.fileReadCorruptFile)
            }
            turntableNode.addChildNode(vehicle)
            // Measure the imported geometry after its axis conversion. Centre
            // the horizontal footprint on a vertical pivot and ground the tyres.
            let bounds = vehicle.boundingBox
            var corners: [SCNVector3] = []
            for x in [bounds.min.x, bounds.max.x] {
                for y in [bounds.min.y, bounds.max.y] {
                    for z in [bounds.min.z, bounds.max.z] {
                        corners.append(vehicle.convertPosition(SCNVector3(x, y, z), to: turntableNode))
                    }
                }
            }
            let minX = corners.map(\.x).min()!, maxX = corners.map(\.x).max()!
            let minZ = corners.map(\.z).min()!, maxZ = corners.map(\.z).max()!
            vehicle.position = SCNVector3(-(minX + maxX) / 2, -corners.map(\.y).min()!, -(minZ + maxZ) / 2)
        } catch {
            wheels = []; headMaterials = []; tailMaterials = []
            loadError = "三维车模未能载入，请在「外观」中切换照片车模。"
            print("Sport_MODEL_LOAD_FAILED: \(error.localizedDescription)")
        }
        setBrightness(0.7)
        apply(wheelAngle: 0, headlights: true, braking: false)
    }

    func setPitch(_ value: Double) {
        let pitch = SportOrbit.boundedPitch(value)
        guard pitch != lastPitch else { return }
        lastPitch = pitch
        let radius = 6.0
        camera.position = SCNVector3(sin(cameraYaw) * cos(pitch) * radius,
                                    0.75 + sin(pitch) * radius,
                                    -cos(cameraYaw) * cos(pitch) * radius)
        // Analytic orbit orientation also handles an exactly straight-on view
        // without a 180-degree look-at quaternion degeneracy.
        camera.eulerAngles = SCNVector3(-pitch, .pi - cameraYaw, 0)
        // Size stays constant throughout each turn at the selected elevation.
        camera.camera?.orthographicScale = max(1.38, (1.45 * cos(pitch) + hypot(3.87, 1.92) * sin(pitch)) * 0.57)
    }

    func rotateVehicle(_ angle: Double) {
        turntableNode.eulerAngles.y = Float(angle)
    }

    func setBrightness(_ value: Double) {
        let level = value.isFinite ? min(max(value, 0.2), 1) : 0.7
        guard level != lastBrightness else { return }
        lastBrightness = level
        keyLight.intensity = CGFloat(280 * level)
        fillLight.intensity = CGFloat(110 * level)
        ambientLight.intensity = CGFloat(65 * level)
        scene.lightingEnvironment.intensity = CGFloat(0.50 * level)
    }

    func apply(wheelAngle: Double, headlights: Bool, braking: Bool) {
        if wheelAngle.isFinite && lastAngle != wheelAngle {
            for wheel in wheels { wheel.eulerAngles.x = Float(wheelAngle) }
            lastAngle = wheelAngle
        }
        // Do not replace emission.contents: it contains the lamp pattern mask.
        if lastHeadlights != headlights {
            for mat in headMaterials { mat.emission.intensity = headlights ? 4.5 : 0 }
            lastHeadlights = headlights
        }
        if lastBraking != braking {
            for mat in tailMaterials { mat.emission.intensity = braking ? 9.0 : 0.015 }
            lastBraking = braking
        }
    }

    private func light(_ light: SCNLight, at position: SCNVector3) {
        light.type = .directional
        let node = SCNNode(); node.light = light; node.position = position
        node.look(at: SCNVector3(0, 0.5, 0)); scene.rootNode.addChildNode(node)
    }

    private func addContactShadow() {
        // Soft visual contact cue; follows the showcase footprint, not telemetry.
        let format = UIGraphicsImageRendererFormat(); format.scale = 1
        let texture = UIGraphicsImageRenderer(size: CGSize(width: 256, height: 256), format: format).image { context in
            let colors = [UIColor.black.withAlphaComponent(0.65).cgColor,
                          UIColor.black.withAlphaComponent(0.42).cgColor,
                          UIColor.clear.cgColor] as CFArray
            if let gradient = CGGradient(colorsSpace: CGColorSpaceCreateDeviceRGB(), colors: colors, locations: [0, 0.5, 1]) {
                context.cgContext.drawRadialGradient(gradient, startCenter: CGPoint(x: 128, y: 128), startRadius: 0,
                                                    endCenter: CGPoint(x: 128, y: 128), endRadius: 128, options: [])
            }
        }
        let floor = SCNPlane(width: 2.25, height: 4.2)
        let material = SCNMaterial()
        material.lightingModel = .constant
        material.diffuse.contents = texture
        material.isDoubleSided = true
        material.writesToDepthBuffer = false
        floor.materials = [material]
        let shadow = SCNNode(geometry: floor)
        shadow.name = "Showcase_Contact_Shadow"
        shadow.eulerAngles.x = -.pi / 2
        shadow.position.y = -0.003
        shadow.renderingOrder = -1
        turntableNode.addChildNode(shadow)
    }

    private func refineFinish(_ material: SCNMaterial) {
        // Keep the source UV maps, badges and lamp emission masks. USD import
        // does not consistently carry Blender's second-layer coat into SceneKit.
        material.lightingModel = .physicallyBased
        for property in [material.diffuse, material.normal, material.roughness,
                         material.metalness, material.ambientOcclusion, material.emission] {
            property.maxAnisotropy = 8
            property.minificationFilter = .linear
            property.magnificationFilter = .linear
            property.mipFilter = .linear
        }
        switch material.name {
        case "Paint_Owner_Navy":
            // The reference paint is solid/non-metallic; colour comes from the asset.
            material.metalness.contents = 0.0
            material.roughness.contents = 0.255
            material.clearCoat.contents = 0.55
            material.clearCoatRoughness.contents = 0.13
        case "Roof_Mirror_Black":
            material.metalness.contents = 0.12
            material.roughness.contents = 0.24
            material.clearCoat.contents = 0.25
            material.clearCoatRoughness.contents = 0.16
        case "windows":
            material.roughness.contents = 0.17
            material.clearCoat.contents = 0.25
            material.clearCoatRoughness.contents = 0.12
        default: break
        }
    }

    private static func studioEnvironment() -> UIImage {
        // Local equirectangular studio with long neutral softboxes. Strong shape
        // contrast comes from reflections, not a brighter blue diffuse colour.
        // Generated once; no per-frame textures or external image downloads.
        let format = UIGraphicsImageRendererFormat(); format.scale = 1
        return UIGraphicsImageRenderer(size: CGSize(width: 1024, height: 512), format: format).image { context in
            let cg = context.cgContext
            let colors = [UIColor(white: 0.025, alpha: 1).cgColor,
                          UIColor(white: 0.12, alpha: 1).cgColor,
                          UIColor(white: 0.055, alpha: 1).cgColor,
                          UIColor(white: 0.015, alpha: 1).cgColor] as CFArray
            if let gradient = CGGradient(colorsSpace: CGColorSpaceCreateDeviceRGB(), colors: colors, locations: [0, 0.34, 0.60, 1]) {
                cg.drawLinearGradient(gradient, start: .zero, end: CGPoint(x: 0, y: 512), options: [])
            }
            func softbox(_ rect: CGRect, color: UIColor, blur: CGFloat) {
                cg.saveGState()
                cg.setShadow(offset: .zero, blur: blur, color: color.withAlphaComponent(0.55).cgColor)
                color.setFill()
                UIBezierPath(roundedRect: rect, cornerRadius: min(rect.height, rect.width) * 0.35).fill()
                cg.restoreGState()
            }
            softbox(CGRect(x: 120, y: 130, width: 220, height: 12),
                    color: UIColor(red: 0.76, green: 0.78, blue: 0.82, alpha: 1), blur: 8)
            softbox(CGRect(x: 605, y: 120, width: 250, height: 14),
                    color: UIColor(white: 0.78, alpha: 1), blur: 9)
            softbox(CGRect(x: 450, y: 195, width: 12, height: 100),
                    color: UIColor(red: 0.82, green: 0.78, blue: 0.73, alpha: 1), blur: 6)
            softbox(CGRect(x: 824, y: 210, width: 10, height: 80),
                    color: UIColor(white: 0.55, alpha: 1), blur: 6)
        }
    }
}
