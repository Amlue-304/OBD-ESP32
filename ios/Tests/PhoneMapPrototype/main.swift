import Foundation
@main
struct PhoneMapPrototypeChecks {
    static func main() async throws {
        let root = URL(fileURLWithPath: CommandLine.arguments[1], isDirectory: true)
        let cache = root.appendingPathComponent("fixture-cache", isDirectory: true)
        try FileManager.default.createDirectory(at: cache, withIntermediateDirectories: true)
        for file in (try FileManager.default.contentsOfDirectory(at: cache, includingPropertiesForKeys: nil)) where file.lastPathComponent.hasPrefix("image-") {
            try FileManager.default.removeItem(at: file)
        }
        let prefix = "https://tiles.openfreemap.org/planet/offline-test/"
        try JSONSerialization.data(withJSONObject: ["tiles": [prefix+"{z}/{x}/{y}.pbf"]]).write(to: cache.appendingPathComponent("source.json"))
        let version = String(PhoneMapStore.crc32(Data(prefix.utf8)), radix: 16)
        for x in [14552,14553] {
            let fixtures=ProcessInfo.processInfo.environment["MAP_TEST_FIXTURES"] ?? "build/support/map-fixtures"
            let source = URL(fileURLWithPath: "\(fixtures)/\(x)-6451.pbf")
            try Data(contentsOf: source).write(to: cache.appendingPathComponent("tile-\(version)-\(x)-6451.pbf"))
        }
        for x in [14552,14553] {
            let fixtures=ProcessInfo.processInfo.environment["MAP_TEST_FIXTURES"] ?? "build/support/map-fixtures"
            let source = URL(fileURLWithPath: "\(fixtures)/\(x)-6452.pbf")
            try Data(contentsOf: source).write(to: cache.appendingPathComponent("tile-\(version)-\(x)-6452.pbf"))
        }
        let store = PhoneMapStore(directory: cache)
        let coordinate = NavCoordinate(latitude: 35.681236, longitude: 139.767125)
        var measurements: [[String: Int]] = []
        for theme: UInt8 in [0, 1, 2, 3, 4] { for width in [150, 400, 1000] {
            var status = Data(repeating: 0, count: 32);status[0]=77;status[1]=82;status[2]=1;status[3]=1
            status[4]=UInt8(truncatingIfNeeded: width);status[5]=UInt8(width >> 8);status[6]=theme;status[28]=1
            guard let demand = PhoneMapDemand(status) else { fatalError("demand rejected") }
            var image = try await store.prepare(demand, center: coordinate);image.id=42
            precondition(image.covers(coordinate));precondition(!image.covers(NavCoordinate(latitude: 36, longitude: 140)))
            precondition(image.bytes.count > 100 && image.bytes.count <= 262_144)
            precondition(image.bytes.withUnsafeBytes { mini_phone_image_validate($0.bindMemory(to: UInt8.self).baseAddress, image.bytes.count) })
            let cached = try await store.prepare(demand, center: coordinate)
            precondition(cached.bytes == image.bytes && cached.crc == image.crc)
            // Change the zlib checksum, rather than a possibly unused padding bit.
            var corrupt = image.bytes;corrupt[corrupt.count-1] ^= 0x80
            precondition(!corrupt.withUnsafeBytes { mini_phone_image_validate($0.bindMemory(to: UInt8.self).baseAddress, corrupt.count) })
            for maximum in [32, 182, 512] {
                var upload=PhoneMapUpload(image: image);var wire=Data(),frames=0,dataBytes=0
                while let p=upload.next(maximum: maximum) {
                    precondition(p.count <= maximum && p[0] == 82)
                    if p[1] == 2 { dataBytes += p.count-10 }
                    // Retrieving the next frame twice before an ACK must not
                    // consume bytes or move the route/GPS scheduler forward.
                    precondition(upload.next(maximum: maximum) == p)
                    wire.append(UInt8(truncatingIfNeeded: p.count));wire.append(UInt8(p.count >> 8));wire.append(p)
                    upload.acknowledge();frames += 1;precondition(frames < 100_000)
                }
                precondition(upload.committed && upload.offset == image.bytes.count && dataBytes == image.bytes.count)
                if theme==0 && width==150 && maximum==182 { try wire.write(to: root.appendingPathComponent("swift-map-wire.bin")) }
            }
            var retry = PhoneMapUpload(image: image)
            _ = retry.next(maximum: 182);retry.acknowledge()
            let first = retry.next(maximum: 182)!;retry.acknowledge()
            _ = retry.next(maximum: 182);retry.acknowledge()
            precondition(retry.confirm(received: 0));precondition(retry.next(maximum: 182) == first)
            precondition(!retry.confirm(received: image.bytes.count + 1))
            measurements.append(["theme": Int(theme), "width": width, "bytes": image.bytes.count, "prepare_ms_mac": image.prepareMs, "cache_ms_mac": cached.prepareMs])
        } }
        precondition(PhoneMapDemand(Data([77,82,1])) == nil)
        precondition(PhoneMapStore.crc32(Data("123456789".utf8)) == 0xcbf43926)
        try JSONSerialization.data(withJSONObject: measurements, options: [.prettyPrinted, .sortedKeys]).write(to: root.appendingPathComponent("phone-render-mac.json"))
        if CommandLine.arguments.contains("--live") {
            var status = Data(repeating: 0, count: 32);status[0]=77;status[1]=82;status[2]=1;status[3]=1;status[4]=150;status[28]=1
            let demand = PhoneMapDemand(status)!
            let live = PhoneMapStore(directory: root.appendingPathComponent("live-public-cache", isDirectory: true))
            let image = try await live.prepare(demand, center: coordinate)
            precondition(image.bytes.count > 100 && image.bytes.withUnsafeBytes { mini_phone_image_validate($0.bindMemory(to: UInt8.self).baseAddress, image.bytes.count) })
            print("Live OpenFreeMap -> URLSession -> phone renderer -> compressed map: passed (public fixture)")
        }
        print("Phone pre-render, offline raw/image cache, corruption checks and 32/182/512-byte ACK-paced framing passed (public Tokyo fixture; Mac timings only)")
    }
}
