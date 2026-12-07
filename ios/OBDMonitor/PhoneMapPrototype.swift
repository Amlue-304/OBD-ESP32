import Foundation

struct PhoneMapDemand: Equatable {
    static let roadMatchCapability: UInt32 = 1 << 8
    let version: UInt8, cacheSlot: Int?, cacheRevision: UInt32
    let enabled: Bool, state: UInt8
    let width: Int, theme: UInt8, id: UInt32, generation: UInt32
    let received: UInt32, length: UInt32
    let latitudeE7: Int32, longitudeE7: Int32
    let capabilities: UInt32
    var mapPageClosed: Bool { capabilities & 8192 != 0 }
    var surfaceOnly: Bool { capabilities & 512 != 0 }
    var localRadar: Bool { version == 2 && state == 0 && theme == 1 && capabilities & 16 != 0 }
    var demoSupported: Bool { version == 2 && state == 0 && capabilities & 1024 != 0 }
    var demoActive: Bool { demoSupported && capabilities & 2048 != 0 }
    var demoPaused: Bool { demoActive && capabilities & 4096 != 0 }
    var emptyTileInventory: Bool { version == 2 && state == 0 && capabilities & 128 != 0 }
    init?(_ data: Data) {
        guard data.count == 32, data[0]==77,data[1]==82,[1,2].contains(data[2]) else { return nil }
        version=data[2]
        capabilities=version==2 && data[7]==0 ? data.u32(16):0
        width = Int(data[4]) | Int(data[5]) << 8; theme = data[6]
        guard [150, 400, 1000].contains(width), MapVisualStyle(rawValue: theme) != nil, data[3] <= 1, data[7] <= 4 else { return nil }
        enabled = data[3] == 1; state = data[7]; id = data.u32(8); generation = data.u32(28)
        if version==2 && state==0 { let value=data.u32(12);cacheSlot=Int(value&255)<16 ? Int(value&255):nil;cacheRevision=value>>8;received=0;length=0 }
        else { cacheSlot=nil;cacheRevision=0;received=data.u32(12);length=data.u32(16) }
        guard received <= length, length <= 262_144 else { return nil }
        latitudeE7 = Int32(bitPattern: data.u32(20)); longitudeE7 = Int32(bitPattern: data.u32(24))
    }
}
struct PhoneMapImage {
    var id: UInt32, generation: UInt32
    let latitudeE7: Int32, longitudeE7: Int32, width: Int, theme: UInt8
    let bytes: Data, crc: UInt32
    let prepareMs: Int
    var tile: PhoneTileKey? = nil
    var preview = false
    func covers(_ coordinate: NavCoordinate) -> Bool {
        let center = NavCoordinate(latitude: Double(latitudeE7)/1e7, longitude: Double(longitudeE7)/1e7)
        return center.distance(to: coordinate) < Double(width) * 48 / 466
    }
}
struct PhoneMapUpload {
    let image: PhoneMapImage
    private(set) var phase = 0, offset = 0
    private var outstanding = 0
    var committed: Bool { phase == 3 }
    mutating func next(maximum: Int) -> Data? {
        guard maximum >= (image.tile == nil ? 32:40) else { return nil }
        switch phase {
        case 0:
            var p = Data(repeating: 0, count: image.tile == nil ? 32:40);p[0] = 82;p[1] = 1
            p.put(image.id, at: 4);p.put(UInt32(bitPattern: image.latitudeE7), at: 8);p.put(UInt32(bitPattern: image.longitudeE7), at: 12)
            p[16] = UInt8(truncatingIfNeeded: image.width);p[17] = UInt8(image.width >> 8);p[18] = image.theme
            p.put(UInt32(image.bytes.count), at: 20);p.put(image.crc, at: 24);p.put(image.generation, at: 28)
            if let key=image.tile { p.put(UInt32(key.x),at:8);p.put(UInt32(key.y),at:12);p[19]=2;p.put(UInt32(bitPattern:key.referenceLatitude),at:32);p.put(key.source,at:36) }
            else if image.preview { p[19]=3 }
            return p
        case 1:
            outstanding = min(maximum - 10, image.bytes.count - offset)
            var p = Data(repeating: 0, count: 10);p[0] = 82;p[1] = 2;p.put(image.id, at: 2);p.put(UInt32(offset), at: 6)
            p.append(image.bytes.subdata(in: offset..<(offset + outstanding)));return p
        case 2:
            var p = Data(repeating: 0, count: 6);p[0] = 82;p[1] = 3;p.put(image.id, at: 2);return p
        default: return nil
        }
    }
    mutating func acknowledge() {
        if phase == 0 { phase = 1 }
        else if phase == 1 { offset += outstanding;if offset == image.bytes.count { phase = 2 } }
        else if phase == 2 { phase = 3 }
    }
    /// A bounded write-command burst is acknowledged by the device's actual
    /// contiguous byte offset. Dropped commands rewind to that offset.
    mutating func confirm(received: Int) -> Bool {
        guard phase >= 1, phase <= 2, received >= 0, received <= offset else { return false }
        offset = received;outstanding = 0;phase = offset == image.bytes.count ? 2 : 1;return true
    }
}
private extension Data {
    func u32(_ at: Int) -> UInt32 { (0..<4).reduce(0) { $0 | UInt32(self[at + $1]) << ($1 * 8) } }
    mutating func put(_ value: UInt32, at: Int) { for i in 0..<4 { self[at+i] = UInt8(truncatingIfNeeded: value >> (i*8)) } }
}

/// App-owned OpenFreeMap data, rendered by our existing map code off the UI
/// thread. No Google/Apple screenshots or SDK background rendering is involved.
actor PhoneMapStore {
    static let shared = PhoneMapStore()
    private let root: URL
    private var sourcePrefix: String?
    private func stage(_ value: String) {
        let report: [String: Any] = ["stage": value, "uptime": ProcessInfo.processInfo.systemUptime]
        if let data = try? JSONSerialization.data(withJSONObject: report) { try? data.write(to: root.appendingPathComponent("prepare-status.json"), options: .atomic) }
    }
    init(directory: URL? = nil) {
        root = directory ?? FileManager.default.urls(for: .applicationSupportDirectory, in: .userDomainMask)[0].appendingPathComponent("PhoneMapPrototype-v1", isDirectory: true)
        try? FileManager.default.createDirectory(at: root, withIntermediateDirectories: true)
    }
    private func download(_ url: URL, limit: Int) async throws -> Data {
        var request = URLRequest(url: url);request.timeoutInterval = 15
        request.setValue("OBD-Monitor-PhoneMapPrototype/1.0", forHTTPHeaderField: "User-Agent")
        let (data, response) = try await URLSession.shared.data(for: request)
        guard (response as? HTTPURLResponse)?.statusCode == 200, !data.isEmpty, data.count <= limit else { throw URLError(.badServerResponse) }
        return data
    }
    private func prefix() async throws -> String {
        if let sourcePrefix { return sourcePrefix }
        let file = root.appendingPathComponent("source.json")
        var data = try? Data(contentsOf: file)
        let age = (try? file.resourceValues(forKeys: [.contentModificationDateKey]).contentModificationDate).map { Date().timeIntervalSince($0) } ?? .infinity
        if data == nil || age > 86400 {
            do { data = try await download(URL(string: "https://tiles.openfreemap.org/planet")!, limit: 65_536) }
            catch { if data == nil { throw error } }
        }
        guard let data, let json = try JSONSerialization.jsonObject(with: data) as? [String: Any],
              let tile = (json["tiles"] as? [String])?.first,
              tile.hasPrefix("https://tiles.openfreemap.org/planet/"), let range = tile.range(of: "{z}") else {
            try? FileManager.default.removeItem(at: file);throw URLError(.cannotParseResponse)
        }
        let value = String(tile[..<range.lowerBound]);sourcePrefix = value;try data.write(to: file, options: .atomic);return value
    }
    private func trim(_ prefix: String, limit: Int) {
        let fm = FileManager.default
        let files = ((try? fm.contentsOfDirectory(at: root, includingPropertiesForKeys: [.contentModificationDateKey, .fileSizeKey])) ?? [])
            .filter { $0.lastPathComponent.hasPrefix(prefix) }
            .map { url -> (URL, Date, Int) in let a = try? url.resourceValues(forKeys: [.contentModificationDateKey, .fileSizeKey]);return (url, a?.contentModificationDate ?? .distantPast, a?.fileSize ?? 0) }
            .sorted { $0.1 < $1.1 }
        var size = files.reduce(0) { $0 + $1.2 }
        var count = files.count
        for (url, _, bytes) in files where size > limit || count > (prefix == "tile-" ? 128 : 256) {
            try? fm.removeItem(at: url);size -= bytes;count -= 1
        }
    }
    func prepare(_ demand: PhoneMapDemand, center: NavCoordinate) async throws -> PhoneMapImage {
        guard center.valid else { throw URLError(.badURL) }
        stage("cache")
        let started = ProcessInfo.processInfo.systemUptime
        let lat = Int32((center.latitude * 1e7).rounded()), lon = Int32((center.longitude * 1e7).rounded())
        let variant = demand.surfaceOnly ? "-surface" : ""
        let key = "image-\(lat)-\(lon)-\(demand.width)-\(demand.theme)\(variant).bin"
        let file = root.appendingPathComponent(key)
        let compressed: Data
        if let cached = try? Data(contentsOf: file), !cached.isEmpty, cached.count <= 262_144,
           cached.withUnsafeBytes({ mini_phone_image_validate($0.bindMemory(to: UInt8.self).baseAddress, cached.count) }) { compressed = cached }
        else {
            stage("source");let prefix = try await prefix()
            let tileVersion = String(Self.crc32(Data(prefix.utf8)), radix: 16)
            let x = (center.longitude + 180) / 360 * 16384
            let a = center.latitude * .pi / 180
            let y = (1 - log(tan(a) + 1 / cos(a)) / .pi) / 2 * 16384
            let span = Double(demand.width) / (cos(a) * 40075016.686 / 16384) * 640 / 466
            let xs = Array(Int(floor(x-span/2))...Int(floor(x+span/2)))
            let ys = Array(Int(floor(y-span/2))...Int(floor(y+span/2)))
            guard xs.count * ys.count <= 4 else { throw URLError(.dataLengthExceedsMaximum) }
            var tiles: [(Int, Int, Data)] = []
            for xx in xs { for yy in ys {
                try Task.checkCancellation()
                let tx = (xx % 16384 + 16384) % 16384
                guard (0..<16384).contains(yy) else { throw URLError(.badURL) }
                let tileFile = root.appendingPathComponent("tile-\(tileVersion)-\(tx)-\(yy).pbf")
                let data: Data
                if let cached = try? Data(contentsOf: tileFile), !cached.isEmpty, cached.count <= 2_097_152 { data = cached }
                else {
                    stage("download-\(tiles.count+1)-of-\(xs.count*ys.count)")
                    data = try await download(URL(string: "\(prefix)14/\(tx)/\(yy).pbf")!, limit: 2_097_152)
                    try data.write(to: tileFile, options: .atomic);trim("tile-", limit: 24*1024*1024)
                }
                tiles.append((tx, yy, data))
            } }
            try Task.checkCancellation()
            stage("parse")
            guard let scene = mini_phone_scene_create(lat, lon, UInt32(demand.width), UInt32(demand.theme)) else { throw URLError(.cannotDecodeContentData) }
            defer { mini_phone_scene_destroy(scene) }
            if demand.surfaceOnly { mini_phone_scene_surface_only(scene) }
            for (tx, ty, data) in tiles {
                let valid = data.withUnsafeBytes { mini_phone_scene_add(scene, Int32(tx), Int32(ty), $0.bindMemory(to: UInt8.self).baseAddress, data.count) }
                guard valid else {
                    try? FileManager.default.removeItem(at: root.appendingPathComponent("tile-\(tileVersion)-\(tx)-\(ty).pbf"))
                    throw URLError(.cannotDecodeContentData)
                }
            }
            var output = [UInt8](repeating: 0, count: 262_144), length = 0, crc: UInt32 = 0
            stage("render-compress")
            guard mini_phone_scene_encode(scene, &output, output.count, &length, &crc) else { throw URLError(.cannotDecodeContentData) }
            compressed = Data(output.prefix(length));try compressed.write(to: file, options: .atomic);trim("image-", limit: 16*1024*1024)
        }
        stage("ready")
        return PhoneMapImage(id: 0, generation: demand.generation, latitudeE7: lat, longitudeE7: lon, width: demand.width, theme: demand.theme,
                             bytes: compressed, crc: Self.crc32(compressed), prepareMs: Int((ProcessInfo.processInfo.systemUptime-started)*1000))
    }
    static func crc32(_ data: Data) -> UInt32 {
        data.withUnsafeBytes { mini_phone_crc32($0.bindMemory(to:UInt8.self).baseAddress,data.count) }
    }
}
