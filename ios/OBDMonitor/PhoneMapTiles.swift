import Foundation
import CryptoKit

struct PhoneTileKey: Hashable {
    let x: Int, y: Int, referenceLatitude: Int32, width: Int, theme: UInt8, source: UInt32
    var gridCount: Int { Int(mini_phone_grid_count(referenceLatitude, UInt32(width))) }
    var coordinate: NavCoordinate {
        let n=Double(gridCount)
        return NavCoordinate(latitude: atan(sinh(.pi*(1-2*(Double(y)+0.5)/n)))*180 / .pi,
                             longitude: (Double(x)+0.5)/n*360-180)
    }
    func diskKey(_ sourceID: String, surfaceOnly: Bool = false) -> String { "raster/\(surfaceOnly ? "r2-surface-1" : "r2-1")/\(sourceID)/\(width)/\(theme)/\(referenceLatitude)/\(x)/\(y)" }
    var rawTiles: [PhoneRawTile] {
        let n=Double(gridCount), cx=(Double(x)+0.5)*16384/n, cy=(Double(y)+0.5)*16384/n
        // Include stroke/area clipping margin around the 256-pixel crop.
        let half=176*16384/(n*256)
        var result=Set<PhoneRawTile>()
        for xx in Int(floor(cx-half))...Int(floor(cx+half)) { for yy in Int(floor(cy-half))...Int(floor(cy+half)) {
            if (0..<16384).contains(yy) { result.insert(PhoneRawTile(x:(xx%16384+16384)%16384,y:yy)) }
        } }
        return result.sorted { ($0.y,$0.x)<($1.y,$1.x) }
    }
    static func sourceToken(_ sourceID: String, surfaceOnly: Bool = false) -> UInt32 {
        let namespace = surfaceOnly ? "r2-surface-1/" : "r2-1/"
        let digest=Array(SHA256.hash(data:Data((namespace+sourceID).utf8)))
        let value=(0..<4).reduce(UInt32(0)) { $0 | UInt32(digest[$1]) << ($1*8) };return value==0 ? 1 : value
    }
    static func neighborhood(at coordinate: NavCoordinate, reference: Int32, width: Int, theme: UInt8, source: UInt32) -> [Self] {
        let n=Int(mini_phone_grid_count(reference,UInt32(width)));guard coordinate.valid,n>0 else { return [] }
        let x=Int(floor((coordinate.longitude+180)/360*Double(n)))%n
        let radians=coordinate.latitude * .pi/180
        let y=Int(floor((1-asinh(tan(radians)) / .pi)/2*Double(n)))
        return (-1...1).flatMap { dy in (-1...1).compactMap { dx in
            guard (0..<n).contains(y+dy) else { return nil }
            return Self(x:(x+dx+n)%n,y:y+dy,referenceLatitude:reference,width:width,theme:theme,source:source)
        } }.sorted { a,b in
            let da=min(abs(a.x-x),n-abs(a.x-x))+abs(a.y-y),db=min(abs(b.x-x),n-abs(b.x-x))+abs(b.y-y)
            return da==db ? (a.y,a.x)<(b.y,b.x) : da<db
        }
    }
}
struct PhoneTilePlan {
    let source: PhoneMapSource
    let required: [PhoneTileKey], ahead: [PhoneTileKey]
    var ordered: [PhoneTileKey] { required+ahead }
}
struct PhoneTileInventory {
    let slot: Int, key: PhoneTileKey?
    init?(_ data: Data) {
        guard data.count==32,Array(data.prefix(3))==[77,73,2],data[3]<16 else { return nil }
        slot=Int(data[3])
        if data[11]==0 { key=nil;return }
        let width=Int(data[8])|Int(data[9])<<8,theme=data[10]
        let k=PhoneTileKey(x:Int(Int32(bitPattern:data.tileU32(16))),y:Int(Int32(bitPattern:data.tileU32(20))),referenceLatitude:Int32(bitPattern:data.tileU32(12)),width:width,theme:theme,source:data.tileU32(24))
        guard [150,400,1000].contains(width),MapVisualStyle(rawValue:theme) != nil,k.gridCount>0,(0..<k.gridCount).contains(k.x),(0..<k.gridCount).contains(k.y) else { return nil }
        key=k
    }
}
extension Data {
    func tileU32(_ at: Int) -> UInt32 { (0..<4).reduce(0) { $0 | UInt32(self[at+$1]) << ($1*8) } }
    mutating func tilePut(_ value: UInt32, at: Int) { for i in 0..<4 { self[at+i]=UInt8(truncatingIfNeeded:value >> (i*8)) } }
}

actor PhoneMapDownloadGate {
    private var active=0
    private var waiting:[CheckedContinuation<Void,Never>]=[]
    func acquire() async throws {
        if active<2 { active+=1 } else { await withCheckedContinuation { waiting.append($0) } }
        if Task.isCancelled { release();throw CancellationError() }
    }
    func release() { if waiting.isEmpty { active-=1 } else { waiting.removeFirst().resume() } }
}

private final class PhoneMapGeometry {
    let handle: UnsafeMutableRawPointer
    init?(_ tile: PhoneRawTile, data: Data) {
        guard let handle=data.withUnsafeBytes({mini_phone_geometry_create(Int32(tile.x),Int32(tile.y),$0.bindMemory(to:UInt8.self).baseAddress,data.count)}) else { return nil };self.handle=handle
    }
    deinit { mini_phone_geometry_destroy(handle) }
}
private final class PhoneRoadMatcher {
    let handle: UnsafeMutableRawPointer
    init?() {
        guard let handle = mini_phone_matcher_create() else { return nil }
        self.handle = handle
    }
    deinit { mini_phone_matcher_destroy(handle) }
}
actor PhoneTileStore {
    static let shared=PhoneTileStore()
    private let root: URL, legacy: URL
    private var database: PhoneMapDatabase?
    private let session: URLSession
    private let gate=PhoneMapDownloadGate()
    private var downloads:[String:Task<Data,Error>]=[:]
    private var geometries:[String:PhoneMapGeometry]=[:]
    private var geometryOrder:[String]=[]
    private var roadMatcher: (session: UUID, state: PhoneRoadMatcher)?
    private var metrics:[String:Double]=[:]
    private func metric(_ name:String,_ value:Double) { metrics[name,default:0]+=value }
    private func saveMetrics(_ phase:String) {
        var report:[String:Any]=["phase":phase,"uptime":ProcessInfo.processInfo.systemUptime,"measurements":metrics]
        report["decoded_geometry_resident"]=geometries.count
        if let data=try? JSONSerialization.data(withJSONObject:report,options:[.sortedKeys]) { try? data.write(to:root.appendingPathComponent("performance.json"),options:.atomic) }
    }
    private var refreshing: Task<Void,Never>?
    init(directory: URL? = nil, legacyDirectory: URL? = nil) {
        let support=FileManager.default.urls(for:.applicationSupportDirectory,in:.userDomainMask)[0]
        root=directory ?? support.appendingPathComponent("PhoneMapCache-v2",isDirectory:true)
        legacy=legacyDirectory ?? support.appendingPathComponent("PhoneMapPrototype-v1",isDirectory:true)
        try? FileManager.default.createDirectory(at:root,withIntermediateDirectories:true)
        var excluded=root;var values=URLResourceValues();values.isExcludedFromBackup=true;try? excluded.setResourceValues(values)
        database=try? PhoneMapDatabase(url:root.appendingPathComponent("maps.sqlite"))
        let config=URLSessionConfiguration.ephemeral;config.timeoutIntervalForRequest=12;config.timeoutIntervalForResource=25
        config.httpMaximumConnectionsPerHost=2;session=URLSession(configuration:config)
    }
    private func db() throws -> PhoneMapDatabase { guard let database else { throw PhoneMapCacheError.database };return database }
    private func fetch(_ url: URL, limit: Int) async throws -> Data {
        let started=ProcessInfo.processInfo.systemUptime
        try await gate.acquire()
        do {
            var r=URLRequest(url:url);r.setValue("OBD-Monitor-TileCache/2.0",forHTTPHeaderField:"User-Agent")
            let (data,response)=try await session.data(for:r)
            guard (response as? HTTPURLResponse)?.statusCode==200,!data.isEmpty,data.count<=limit else { throw PhoneMapCacheError.invalidData }
            metric("network_requests",1);metric("network_bytes",Double(data.count));metric("network_ms",(ProcessInfo.processInfo.systemUptime-started)*1000)
            await gate.release();return data
        } catch { await gate.release();throw error }
    }
    private func decodeSource(_ data: Data, fetched: Date) throws -> PhoneMapSource {
        guard let json=try JSONSerialization.jsonObject(with:data) as? [String:Any],let tile=(json["tiles"] as? [String])?.first,
              tile.hasPrefix("https://tiles.openfreemap.org/planet/"),let range=tile.range(of:"{z}") else { throw PhoneMapCacheError.invalidData }
        let prefix=String(tile[..<range.lowerBound]);let id=SHA256.hash(data:Data(prefix.utf8)).map { String(format:"%02x",$0) }.joined()
        return PhoneMapSource(id:id,prefix:prefix,fetched:fetched)
    }
    private func refreshSource() async throws -> PhoneMapSource {
        let data=try await fetch(URL(string:"https://tiles.openfreemap.org/planet")!,limit:65536)
        let source=try decodeSource(data,fetched:Date());try db().saveSource(source);return source
    }
    func source(online: Bool) async throws -> PhoneMapSource {
        let database=try db()
        if try database.sources().isEmpty,let old=try? Data(contentsOf:legacy.appendingPathComponent("source.json")),let source=try? decodeSource(old,fetched:.distantPast) { try database.saveSource(source) }
        if let current=try database.sources().first {
            if online,Date().timeIntervalSince(current.fetched)>86400,refreshing==nil {
                refreshing=Task { [weak self] in guard let self else { return };_ = try? await self.refreshSource();await self.refreshFinished() }
            }
            return current
        }
        guard online else { throw PhoneMapCacheError.outsideSavedArea };return try await refreshSource()
    }
    private func refreshFinished() { refreshing=nil }
    private func legacyFile(_ tile: PhoneRawTile, _ source: PhoneMapSource) -> URL {
        legacy.appendingPathComponent("tile-\(String(PhoneMapStore.crc32(Data(source.prefix.utf8)),radix:16))-\(tile.x)-\(tile.y).pbf")
    }
    private func rawCached(_ tile: PhoneRawTile, source: PhoneMapSource) throws -> Data? {
        let database=try db();if let data=try database.get(tile.key(source.id)) { return data }
        if let data=try? Data(contentsOf:legacyFile(tile,source)),!data.isEmpty,data.count<=2_097_152 {
            try database.put(tile.key(source.id),kind:0,source:source.id,bytes:data);return data
        };return nil
    }
    private func raw(_ tile: PhoneRawTile, source: PhoneMapSource, online: Bool) async throws -> Data {
        if let data=try rawCached(tile,source:source) { return data }
        guard online else { throw PhoneMapCacheError.outsideSavedArea }
        let key=tile.key(source.id)
        if let task=downloads[key] { return try await task.value }
        let task=Task { try await self.fetch(URL(string:"\(source.prefix)14/\(tile.x)/\(tile.y).pbf")!,limit:2_097_152) }
        downloads[key]=task
        do { let data=try await task.value;downloads[key]=nil;try db().put(key,kind:0,source:source.id,bytes:data);return data }
        catch { downloads[key]=nil;throw error }
    }
    func plan(at coordinate: NavCoordinate, width: Int, theme: UInt8, course: Double, speed: Double, route: [NavCoordinate], online: Bool, surfaceOnly: Bool = false) async throws -> PhoneTilePlan {
        guard coordinate.valid else { throw PhoneMapCacheError.invalidData }
        let ref=Int32((coordinate.latitude*10).rounded())*1_000_000
        var chosen=try await source(online:online)
        let geometry=PhoneTileKey.neighborhood(at:coordinate,reference:ref,width:width,theme:theme,source:1)
        var found:PhoneMapSource?
        for source in try db().sources() {
            let raw=Set(geometry.flatMap(\.rawTiles))
            if try raw.allSatisfy({ try db().contains($0.key(source.id)) || FileManager.default.fileExists(atPath:legacyFile($0,source).path) }) { found=source;break }
        }
        if let found { chosen=found }
        else if !online { throw PhoneMapCacheError.outsideSavedArea }
        let token=PhoneTileKey.sourceToken(chosen.id, surfaceOnly: surfaceOnly)
        let required=PhoneTileKey.neighborhood(at:coordinate,reference:ref,width:width,theme:theme,source:token)
        let validSpeed=speed.isFinite&&speed>=0&&speed<=100 ? speed:0
        var ahead:[PhoneTileKey]=[]
        let look=Double(width)*256/466
        if let target=Self.aheadCoordinate(coordinate,course:course,speed:validSpeed,distance:min(look*2,max(look,validSpeed*5)),route:route) {
            ahead=PhoneTileKey.neighborhood(at:target,reference:ref,width:width,theme:theme,source:token).filter { !required.contains($0) }
        }
        return PhoneTilePlan(source:chosen,required:required,ahead:Array(ahead.prefix(16-required.count)))
    }
    static func aheadCoordinate(_ point: NavCoordinate, course: Double, speed: Double, distance: Double, route: [NavCoordinate]) -> NavCoordinate? {
        if route.count>=2 {
            var best=Double.infinity,index=0,fraction=0.0
            for i in 1..<route.count {
                let a=route[i-1].local(to:point),b=route[i].local(to:point),dx=b.0-a.0,dy=b.1-a.1
                let t=max(0,min(1,-(a.0*dx+a.1*dy)/max(0.001,dx*dx+dy*dy))),d=hypot(a.0+t*dx,a.1+t*dy)
                if d<best { best=d;index=i;fraction=t }
            }
            if best<80 {
                var left=distance
                for i in index..<route.count {
                    let start=i==index ? fraction:0,length=route[i-1].distance(to:route[i]),available=length*(1-start)
                    if left<=available&&length>0 { let t=start+left/length;return NavCoordinate(latitude:route[i-1].latitude+(route[i].latitude-route[i-1].latitude)*t,longitude:Self.wrapLongitude(route[i-1].longitude+NavCoordinate.longitudeDelta(route[i].longitude-route[i-1].longitude)*t)) }
                    left-=available
                }
                return route.last
            }
        }
        guard speed>2,course.isFinite,course>=0,course<360 else { return nil }
        let a=course * .pi/180,lat=point.latitude+cos(a)*distance/111320
        return NavCoordinate(latitude:max(-85,min(85,lat)),longitude:wrapLongitude(point.longitude+sin(a)*distance/(111320*cos(point.latitude * .pi/180))))
    }
    private static func wrapLongitude(_ x: Double) -> Double { var v=(x+180).truncatingRemainder(dividingBy:360);if v<0 { v+=360 };return v-180 }
    private func geometry(_ tile: PhoneRawTile, source: PhoneMapSource, data: Data) throws -> PhoneMapGeometry {
        let key=tile.key(source.id)
        if let value=geometries[key] { metric("geometry_hits",1);geometryOrder.removeAll { $0==key };geometryOrder.append(key);return value }
        let started=ProcessInfo.processInfo.systemUptime
        guard let value=PhoneMapGeometry(tile,data:data) else {
            try db().remove(key);try? FileManager.default.removeItem(at:legacyFile(tile,source));throw PhoneMapCacheError.invalidData
        }
        try db().markVerified(key)
        metric("geometry_decodes",1);metric("geometry_decode_ms",(ProcessInfo.processInfo.systemUptime-started)*1000)
        geometries[key]=value;geometryOrder.append(key)
        while geometryOrder.count>4 { geometries.removeValue(forKey:geometryOrder.removeFirst()) }
        return value
    }
    func prepare(_ key: PhoneTileKey, source: PhoneMapSource, online: Bool, generation: UInt32) async throws -> PhoneMapImage {
        let surfaceOnly = key.source == PhoneTileKey.sourceToken(source.id, surfaceOnly: true)
        let started=ProcessInfo.processInfo.systemUptime,database=try db(),disk=key.diskKey(source.id, surfaceOnly: surfaceOnly)
        defer { metric("tile_requests",1);metric("tile_prepare_ms",(ProcessInfo.processInfo.systemUptime-started)*1000);saveMetrics("tile") }
        let bytes:Data
        if let saved=try database.get(disk),saved.withUnsafeBytes({ mini_phone_tile_validate($0.bindMemory(to:UInt8.self).baseAddress,saved.count) }) { bytes=saved }
        else {
            var tiles:[(PhoneRawTile,Data)]=[]
            guard key.rawTiles.count<=4 else { throw PhoneMapCacheError.oversizedArea }
            for tile in key.rawTiles { try Task.checkCancellation();tiles.append((tile,try await raw(tile,source:source,online:online))) }
            try Task.checkCancellation()
            guard let scene=mini_phone_tile_create(Int32(key.x),Int32(key.y),key.referenceLatitude,UInt32(key.width),UInt32(key.theme)) else { throw PhoneMapCacheError.invalidData }
            defer { mini_phone_scene_destroy(scene) }
            if surfaceOnly { mini_phone_scene_surface_only(scene) }
            let decoded=try tiles.map { try geometry($0.0,source:source,data:$0.1) }
            for tile in decoded { guard mini_phone_scene_borrow(scene,tile.handle) else { throw PhoneMapCacheError.invalidData } }
            defer { withExtendedLifetime(decoded) {} }
            var out=[UInt8](repeating:0,count:262144),length=0,crc:UInt32=0
            guard mini_phone_scene_encode(scene,&out,out.count,&length,&crc) else { throw PhoneMapCacheError.invalidData }
            bytes=Data(out.prefix(length));try database.put(disk,kind:1,source:source.id,bytes:bytes)
        }
        let center=key.coordinate
        return PhoneMapImage(id:0,generation:generation,latitudeE7:Int32((center.latitude*1e7).rounded()),longitudeE7:Int32((center.longitude*1e7).rounded()),width:key.width,theme:key.theme,bytes:bytes,crc:PhoneMapStore.crc32(bytes),prepareMs:Int((ProcessInfo.processInfo.systemUptime-started)*1000),tile:key)
    }
    func preview(at point: NavCoordinate,width: Int,theme: UInt8,source: PhoneMapSource,online: Bool,generation: UInt32,surfaceOnly: Bool = false) async throws -> PhoneMapImage {
        let started=ProcessInfo.processInfo.systemUptime,ref=Int32((point.latitude*10).rounded())*1_000_000
        defer { metric("preview_requests",1);metric("preview_prepare_ms",(ProcessInfo.processInfo.systemUptime-started)*1000);saveMetrics("preview") }
        let n=Double(mini_phone_grid_count(ref,UInt32(width))),world=n*256
        let px=((point.longitude+180)/360*world/64).rounded()*64
        let py=(((1-asinh(tan(point.latitude * .pi/180)) / .pi)/2*world)/64).rounded()*64
        let lon=((px/world*360).truncatingRemainder(dividingBy:360)+360).truncatingRemainder(dividingBy:360)-180
        let center=NavCoordinate(latitude:atan(sinh(.pi*(1-2*py/world)))*180 / .pi,longitude:lon)
        let lat=Int32((center.latitude*1e7).rounded()),lng=Int32((center.longitude*1e7).rounded())
        let key="preview/\(surfaceOnly ? "p-surface-1" : "p1")/\(source.id)/\(width)/\(theme)/\(ref)/\(Int(px))/\(Int(py))"
        let database=try db();let bytes:Data
        if let saved=try database.get(key),saved.withUnsafeBytes({mini_phone_tile_validate($0.bindMemory(to:UInt8.self).baseAddress,saved.count)}) { bytes=saved }
        else {
            let cx=(center.longitude+180)/360*16384,cy=(1-asinh(tan(center.latitude * .pi/180)) / .pi)/2*16384
            let half=368*16384/world
            var rawTiles=Set<PhoneRawTile>()
            for x in Int(floor(cx-half))...Int(floor(cx+half)) { for y in Int(floor(cy-half))...Int(floor(cy+half)) { if (0..<16384).contains(y) {rawTiles.insert(PhoneRawTile(x:(x%16384+16384)%16384,y:y))} } }
            guard rawTiles.count<=4 else { throw PhoneMapCacheError.oversizedArea }
            var input:[(PhoneRawTile,Data)]=[]
            for tile in rawTiles.sorted(by: {($0.y,$0.x)<($1.y,$1.x)}) { try Task.checkCancellation();input.append((tile,try await raw(tile,source:source,online:online))) }
            try Task.checkCancellation()
            let decoded=try input.map { try geometry($0.0,source:source,data:$0.1) }
            guard let scene=mini_phone_preview_create(lat,lng,UInt32(width),UInt32(theme)) else { throw PhoneMapCacheError.invalidData }
            defer { mini_phone_scene_destroy(scene);withExtendedLifetime(decoded) {} }
            if surfaceOnly { mini_phone_scene_surface_only(scene) }
            for tile in decoded {guard mini_phone_scene_borrow(scene,tile.handle) else { throw PhoneMapCacheError.invalidData }}
            var out=[UInt8](repeating:0,count:262144),length=0,crc:UInt32=0
            guard mini_phone_scene_encode(scene,&out,out.count,&length,&crc) else { throw PhoneMapCacheError.invalidData }
            bytes=Data(out.prefix(length));try database.put(key,kind:1,source:source.id,bytes:bytes)
        }
        return PhoneMapImage(id:0,generation:generation,latitudeE7:lat,longitudeE7:lng,width:width,theme:theme,bytes:bytes,crc:PhoneMapStore.crc32(bytes),prepareMs:Int((ProcessInfo.processInfo.systemUptime-started)*1000),preview:true)
    }
    func warm(_ keys: [PhoneTileKey], source: PhoneMapSource, online: Bool) async {
        for key in keys { if Task.isCancelled { return };_ = try? await prepare(key,source:source,online:online,generation:0) }
    }
    func matchRoad(for sample: MapLocationSample, sequence: UInt16, session: UUID) -> Data? {
        guard !Task.isCancelled, sample.accuracy <= 25,
              let packet = sample.packet(version: 2, sequence: sequence, at: Date()),
              let sources = try? db().sources() else { return nil }
        let radians = sample.latitude * .pi / 180
        let cx = (sample.longitude + 180) / 360 * 16_384
        let cy = (1 - asinh(tan(radians)) / .pi) / 2 * 16_384
        let margin = 22 * 16_384 / (40_075_016.686 * cos(radians))
        let nearby = Int(floor(cx-margin))...Int(floor(cx+margin))
        let rows = (Int(floor(cy-margin))...Int(floor(cy+margin))).filter { (0..<16_384).contains($0) }
        let needed = nearby.flatMap { x in rows.map { PhoneRawTile(x: (x+16_384)%16_384, y: $0) } }
        for source in sources {
            let tiles = needed.compactMap { tile -> PhoneMapGeometry? in
                if let resident = geometries[tile.key(source.id)] { return resident }
                guard let data = try? rawCached(tile, source: source) else { return nil }
                return try? geometry(tile, source: source, data: data)
            }
            guard !tiles.isEmpty, tiles.count == needed.count else { continue }
            if roadMatcher?.session != session, let matcher = PhoneRoadMatcher() {
                roadMatcher = (session, matcher)
            }
            guard let matcher = roadMatcher, matcher.session == session else { return nil }
            let handles: [UnsafeMutableRawPointer?] = tiles.map(\.handle)
            var output = [UInt8](repeating: 0, count: 10)
            let now = Int64(ProcessInfo.processInfo.systemUptime * 1000)
            let revision = PhoneTileKey.sourceToken(source.id)
            let matched = withExtendedLifetime(tiles) {
                packet.withUnsafeBytes { bytes in
                    handles.withUnsafeBufferPointer {
                        mini_phone_match_location(matcher.state.handle, bytes.bindMemory(to: UInt8.self).baseAddress,
                            packet.count, now, revision, $0.baseAddress, $0.count, &output)
                    }
                }
            }
            return matched ? Data(output) : nil
        }
        return nil
    }

    func prepareCachedWindow(at point: NavCoordinate, width: Int, style: MapVisualStyle) async throws {
        try Task.checkCancellation()
        let theme = style.rawValue
        let plan = try await plan(at: point, width: width, theme: theme, course: -1, speed: 0, route: [], online: false)
        try Task.checkCancellation()
        _ = try await preview(at: point, width: width, theme: theme, source: plan.source, online: false, generation: 0)
        for key in plan.required {
            await Task.yield()
            try Task.checkCancellation()
            _ = try await prepare(key, source: plan.source, online: false, generation: 0)
        }
    }
    func stats() throws -> PhoneMapCacheStats { try db().stats() }
    func packs() throws -> [PhoneOfflinePack] { try db().packs() }
    func clearAutomatic() throws { try db().clearAutomatic() }
    func deletePack(_ id: String) throws { try db().deletePack(id) }
    func createArea(name: String, center: NavCoordinate, radius: Double) async throws -> String {
        guard center.valid,(500...5000).contains(radius) else { throw PhoneMapCacheError.oversizedArea }
        let source=try await source(online:true),a=center.latitude * .pi/180
        let halfX=radius/(cos(a)*40075016.686)*16384,halfY=halfX
        let cx=(center.longitude+180)/360*16384,cy=(1-asinh(tan(a)) / .pi)/2*16384
        var keys=Set<PhoneRawTile>()
        for x in Int(floor(cx-halfX))...Int(floor(cx+halfX)) { for y in Int(floor(cy-halfY))...Int(floor(cy+halfY)) {
            if (0..<16384).contains(y) { keys.insert(PhoneRawTile(x:(x%16384+16384)%16384,y:y)) }
        } }
        guard !keys.isEmpty,keys.count<=256 else { throw PhoneMapCacheError.oversizedArea }
        return try db().createPack(name:name,source:source,tiles:keys.sorted { ($0.y,$0.x)<($1.y,$1.x) })
    }
    func downloadPack(_ id: String, progress: @Sendable (Double)->Void) async throws {
        let started=ProcessInfo.processInfo.systemUptime
        defer { metric("pack_operations",1);metric("pack_save_ms",(ProcessInfo.processInfo.systemUptime-started)*1000);saveMetrics("offline-pack") }
        guard let pack=try db().packs().first(where: { $0.id==id }) else { throw PhoneMapCacheError.database }
        var total=0,done=0,next=0
        // One more response may be in flight when the limit is reached. Keep
        // enough margin below the service 50 MB cap for both bounded responses.
        try await withThrowingTaskGroup(of:(PhoneRawTile,Data).self) { group in
            func enqueue(_ tile:PhoneRawTile) { group.addTask { (tile,try await self.raw(tile,source:pack.source,online:true)) } }
            while next<min(2,pack.tiles.count) { enqueue(pack.tiles[next]);next+=1 }
            while let (tile,data)=try await group.next() {
                try Task.checkCancellation();total+=data.count
                guard total<=44_000_000 else { group.cancelAll();throw PhoneMapCacheError.oversizedArea }
                let key=tile.key(pack.source.id)
                if !(try db().verified(key)) { _ = try geometry(tile,source:pack.source,data:data) }
                if try db().contains(key) { try db().pinExisting(key,to:pack.id) }
                else { try db().put(key,kind:2,source:pack.source.id,bytes:data,pin:id) }
                done+=1;progress(Double(done)/Double(pack.tiles.count))
                if next<pack.tiles.count { enqueue(pack.tiles[next]);next+=1 }
            }
        }
    }
}
