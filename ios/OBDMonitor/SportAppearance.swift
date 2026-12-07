import SwiftUI
import PhotosUI
import ImageIO

/// Only two imported files are retained. Images are loaded on selection, never
/// decoded from disk in the telemetry refresh loop. No networking is involved.
@MainActor
final class SportAppearance: ObservableObject {
    @Published private(set) var background: SportBackground
    @Published private(set) var car: SportCar
    @Published private(set) var backgroundImage: UIImage
    @Published private(set) var carImage: UIImage
    @Published private(set) var hasCustomBackground: Bool
    @Published private(set) var hasCustomCar: Bool
    @Published private(set) var importing = false
    @Published private(set) var presentation: SportCarPresentation
    @Published var error: String?
    private let defaults: UserDefaults
    private let directory: URL
    private let backgroundKey = "sport.appearance.background"
    private let carKey = "sport.appearance.car"
    private let presentationKey = "sport.appearance.carPresentation"

    enum Layer: String { case background, car }

    init(defaults: UserDefaults = .standard, directory: URL? = nil) {
        self.defaults = defaults
        if let stored = defaults.object(forKey: "sport.3d.pitch") as? Double {
            defaults.set(SportOrbit.boundedPitch(stored), forKey: "sport.3d.pitch")
        }
        if let stored = defaults.object(forKey: "sport.3d.yaw") as? Double {
            defaults.set(SportOrbit.normalizedYaw(stored), forKey: "sport.3d.yaw")
        }
        presentation = SportCarPresentation.restored(defaults.data(forKey: "sport.appearance.carPresentation"))
        let resolvedDirectory = directory ?? FileManager.default.urls(for: .applicationSupportDirectory, in: .userDomainMask)[0]
            .appendingPathComponent("SportAppearance", isDirectory: true)
        self.directory = resolvedDirectory
        let customBG = UIImage(contentsOfFile: resolvedDirectory.appendingPathComponent("background.png").path)
        let customCar = UIImage(contentsOfFile: resolvedDirectory.appendingPathComponent("car.png").path)
        hasCustomBackground = customBG != nil
        hasCustomCar = customCar != nil
        let selectedBackground = SportBackground.restored(defaults.string(forKey: backgroundKey), customAvailable: customBG != nil)
        let selectedCar = SportCar.selectedAfterOwnerModelUpgrade(defaults.string(forKey: carKey), customAvailable: customCar != nil,
            alreadyMigrated: defaults.bool(forKey: "sport.appearance.ownerModelV1"))
        defaults.set(selectedCar.rawValue, forKey: carKey)
        defaults.set(true, forKey: "sport.appearance.ownerModelV1")
        background = selectedBackground
        car = selectedCar
        backgroundImage = (selectedBackground == .custom ? customBG : UIImage(named: selectedBackground.assetName)) ?? UIImage()
        carImage = (selectedCar == .custom ? customCar : UIImage(named: selectedCar.assetName)) ?? UIImage()
    }

    func selectBackground(_ selection: SportBackground) {
        let selection = SportBackground.restored(selection.rawValue, customAvailable: hasCustomBackground)
        let image = selection == .custom ? UIImage(contentsOfFile: file(.background).path) : UIImage(named: selection.assetName)
        guard let image else { error = "无法读取这张背景，请重新导入。"; return }
        backgroundImage = image
        background = selection
        defaults.set(selection.rawValue, forKey: backgroundKey)
    }

    func selectCar(_ selection: SportCar) {
        let selection = SportCar.restored(selection.rawValue, customAvailable: hasCustomCar)
        let image = selection == .custom ? UIImage(contentsOfFile: file(.car).path) : UIImage(named: selection.assetName)
        guard let image else { error = "无法读取这张车模，请重新导入。"; return }
        carImage = image
        car = selection
        defaults.set(selection.rawValue, forKey: carKey)
    }

    func importPhoto(_ item: PhotosPickerItem, layer: Layer) async {
        guard !importing else { return }
        importing = true
        defer { importing = false }
        do {
            guard let input = try await item.loadTransferable(type: Data.self) else { throw SportImageError.unreadable }
            let maximum = layer == .background ? 2400 : 1800
            let data = try await Task.detached(priority: .userInitiated) {
                try SportImageImport.prepare(input, maximum: maximum)
            }.value
            guard let image = UIImage(data: data) else { throw SportImageError.unreadable }
            try FileManager.default.createDirectory(at: directory, withIntermediateDirectories: true)
            try data.write(to: file(layer), options: .atomic)
            if layer == .background {
                hasCustomBackground = true
                backgroundImage = image
                background = .custom
                defaults.set(SportBackground.custom.rawValue, forKey: backgroundKey)
            } else {
                hasCustomCar = true
                carImage = image
                car = .custom
                defaults.set(SportCar.custom.rawValue, forKey: carKey)
            }
        } catch {
            self.error = (error as? SportImageError)?.message ?? "导入失败，请确认照片已下载后再试。原来的选择仍然保留。"
        }
    }

    private func file(_ layer: Layer) -> URL { directory.appendingPathComponent(layer.rawValue + ".png") }

    func adjustCar(scale: Double? = nil, rotation: Double? = nil, light: Double? = nil,
                   positionX: Double? = nil, positionY: Double? = nil) {
        let next = SportCarPresentation(scale: scale ?? presentation.scale,
                                     rotation: rotation ?? presentation.rotation,
                                     light: light ?? presentation.light,
                                     positionX: positionX ?? presentation.positionX,
                                     positionY: positionY ?? presentation.positionY)
        guard next != presentation else { return }
        presentation = next
        if let data = try? JSONEncoder().encode(next) { defaults.set(data, forKey: presentationKey) }
    }

    func resetCarPresentation() {
        adjustCar(scale: 1, rotation: 0, light: 0.70, positionX: 0.72, positionY: 0.70)
    }
}

private enum SportImageError: Error {
    case unreadable, tooLarge
    var message: String {
        switch self {
        case .unreadable: return "无法读取图片，请选择普通照片或 PNG 图片。"
        case .tooLarge: return "图片过大，请选择小于 25 MB、4800 万像素以内的图片。"
        }
    }
}

private enum SportImageImport {
    static func prepare(_ input: Data, maximum: Int) throws -> Data {
        guard input.count <= 25 * 1024 * 1024 else { throw SportImageError.tooLarge }
        guard let source = CGImageSourceCreateWithData(input as CFData, nil),
              let properties = CGImageSourceCopyPropertiesAtIndex(source, 0, nil) as? [CFString: Any],
              let width = properties[kCGImagePropertyPixelWidth] as? NSNumber,
              let height = properties[kCGImagePropertyPixelHeight] as? NSNumber else { throw SportImageError.unreadable }
        guard width.doubleValue > 0, height.doubleValue > 0,
              width.doubleValue * height.doubleValue <= 48_000_000 else { throw SportImageError.tooLarge }
        let options: [CFString: Any] = [kCGImageSourceCreateThumbnailFromImageAlways: true,
                                       kCGImageSourceCreateThumbnailWithTransform: true,
                                       kCGImageSourceThumbnailMaxPixelSize: maximum,
                                       kCGImageSourceShouldCacheImmediately: true]
        guard let cgImage = CGImageSourceCreateThumbnailAtIndex(source, 0, options as CFDictionary),
              let data = UIImage(cgImage: cgImage).pngData() else { throw SportImageError.unreadable }
        guard data.count <= 20 * 1024 * 1024 else { throw SportImageError.tooLarge }
        return data
    }
}

struct SportAppearanceSheet: View {
    @ObservedObject var appearance: SportAppearance
    @Environment(\.dismiss) private var dismiss
    @State private var backgroundPhoto: PhotosPickerItem?
    @State private var carPhoto: PhotosPickerItem?
    @AppStorage("sport.3d.headlights") private var headlights = true
    @AppStorage("sport.3d.brakePreview") private var brakePreview = false

    var body: some View {
        NavigationStack {
            Form {
                Section("背景") {
                    Picker("背景图片", selection: Binding(get: { appearance.background }, set: appearance.selectBackground)) {
                        ForEach(SportBackground.allCases.filter { $0 != .custom || appearance.hasCustomBackground }) { choice in
                            Text(choice.title).tag(choice)
                        }
                    }
                    .pickerStyle(.navigationLink)
                    .accessibilityIdentifier("sport-background-picker")
                    PhotosPicker(selection: $backgroundPhoto, matching: .images, preferredItemEncoding: .current) {
                        Label("从相册导入背景", systemImage: "photo.badge.plus")
                    }
                    .disabled(appearance.importing)
                    .accessibilityIdentifier("sport-import-background")
                    if appearance.background.containsCar {
                        Text("背景已含车辆，车模自动隐藏。").font(.footnote).foregroundStyle(.secondary)
                    }
                }
                Section {
                    Picker("车模", selection: Binding(get: { appearance.car }, set: appearance.selectCar)) {
                        ForEach(SportCar.allCases.filter { $0 != .custom || appearance.hasCustomCar }) { choice in
                            Text(choice.title).tag(choice)
                        }
                    }
                    .pickerStyle(.navigationLink)
                    .disabled(appearance.background.containsCar)
                    .accessibilityIdentifier("sport-car-picker")
                    PhotosPicker(selection: $carPhoto, matching: .images, preferredItemEncoding: .current) {
                        Label("从相册导入车模", systemImage: "car.side")
                    }
                    .disabled(appearance.importing || appearance.background.containsCar)
                    .accessibilityIdentifier("sport-import-car")
                } header: {
                    Text("车模")
                } footer: {
                    Text("建议使用透明 PNG；再次导入会替换原车模。位置、大小和亮度可在仪表「调整」中设置。")
                }
                if appearance.car == .model3D {
                    Section {
                        Toggle("大灯预览", isOn: $headlights)
                            .accessibilityIdentifier("sport-3d-headlights")
                        Toggle("刹车灯常亮预览", isOn: $brakePreview)
                            .accessibilityIdentifier("sport-3d-brake-preview")
                    } header: { Text("三维预览") } footer: {
                        Text("左右滑动旋转，双击恢复。灯光仅为预览，不代表实车状态。")
                    }
                    .disabled(appearance.background.containsCar)
                }
                Section {
                    NavigationLink("三维模型来源与许可") { SportModelCreditsView() }
                }
                if appearance.importing { ProgressView("正在导入图片…") }
            }
            .navigationTitle("运动外观")
            .navigationBarTitleDisplayMode(.inline)
            .toolbar { ToolbarItem(placement: .confirmationAction) { Button("完成") { dismiss() } } }
            .onChange(of: backgroundPhoto) { _, item in
                guard let item else { return }
                Task { await appearance.importPhoto(item, layer: .background); backgroundPhoto = nil }
            }
            .onChange(of: carPhoto) { _, item in
                guard let item else { return }
                Task { await appearance.importPhoto(item, layer: .car); carPhoto = nil }
            }
            .alert("图片未导入", isPresented: Binding(get: { appearance.error != nil }, set: { if !$0 { appearance.error = nil } })) {
                Button("好") { appearance.error = nil }
            } message: { Text(appearance.error ?? "") }
        }
        .preferredColorScheme(.dark)
        .tint(.white)
    }


}

private struct SportModelCreditsView: View {
    var body: some View {
        List {
            Section("原模型") {
                Text("2018 Mini John Cooper Works · Ddiaz Design")
                Text("原页面注明基于 Rebel Racing 模型，并致谢 GM25。")
                    .font(.footnote).foregroundStyle(.secondary)
                Link("查看原模型", destination: URL(string: "https://sketchfab.com/3d-models/2018-mini-john-cooper-works-512f4b36c4204ebc99670c936bdf7566")!)
            }
            Section("本项目的改编版") {
                Text("由 esp32-obd 项目改编：深蓝车漆、黑色车顶与后视镜，保留原模型轮毂与贴图，并整理车轮节点用于动画。")
            }
            Section("许可") {
                Text("原模型及本改编版均为 CC BY-NC-SA 4.0：须署名、仅限非商业使用；分享改编版时沿用相同许可。")
                Link("阅读 CC BY-NC-SA 4.0", destination: URL(string: "https://creativecommons.org/licenses/by-nc-sa/4.0/")!)
            }
        }
        .navigationTitle("模型来源与许可")
        .navigationBarTitleDisplayMode(.inline)
    }
}
