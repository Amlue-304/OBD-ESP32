import Foundation
import CryptoKit
import SQLite3

@main struct TileChecks {
    static func require(_ value: @autoclosure () throws -> Bool) rethrows { let checked = try value();precondition(checked) }
    static func main() async throws {
        var radarStatus=Data(repeating:0,count:32)
        radarStatus[0]=77;radarStatus[1]=82;radarStatus[2]=2;radarStatus[3]=1
        radarStatus[4]=150;radarStatus[6]=1;radarStatus[16]=19
        precondition(PhoneMapDemand(radarStatus)?.localRadar == true)
        radarStatus[6]=0;precondition(PhoneMapDemand(radarStatus)?.localRadar == false)
        radarStatus[6]=1;radarStatus[16]=3;precondition(PhoneMapDemand(radarStatus)?.localRadar == false)
        radarStatus[16]=19;radarStatus[7]=1;precondition(PhoneMapDemand(radarStatus)?.localRadar == false)
        radarStatus[7]=0;radarStatus[2]=1;precondition(PhoneMapDemand(radarStatus)?.localRadar == false)

        radarStatus[2]=2;radarStatus[17]=2
        precondition(PhoneMapDemand(radarStatus)?.surfaceOnly == true)
        radarStatus[17]=0
        precondition(PhoneMapDemand(radarStatus)?.surfaceOnly == false)
        radarStatus[17]=4
        precondition(PhoneMapDemand(radarStatus)?.demoSupported == true)
        radarStatus[17]=12
        precondition(PhoneMapDemand(radarStatus)?.demoActive == true)
        radarStatus[17]=28
        precondition(PhoneMapDemand(radarStatus)?.demoPaused == true)
        radarStatus[17]=0
        precondition(PhoneMapDemand(radarStatus)?.demoActive == false)

        radarStatus[2]=2;radarStatus[17]=32
        precondition(PhoneMapDemand(radarStatus)?.mapPageClosed == true)
        radarStatus[17]=0
        precondition(PhoneMapDemand(radarStatus)?.mapPageClosed == false)

        let root=URL(fileURLWithPath:CommandLine.arguments[1],isDirectory:true)
        let test=root.appendingPathComponent("tile-fixture-cache",isDirectory:true)
        try? FileManager.default.removeItem(at:test)
        try FileManager.default.createDirectory(at:test,withIntermediateDirectories:true)
        let small=try PhoneMapDatabase(url:test.appendingPathComponent("small.sqlite"),automaticLimit:10,savedLimit:20)
        let source=PhoneMapSource(id:"fixture",prefix:"https://tiles.openfreemap.org/planet/offline-test/",fetched:Date())
        try small.saveSource(source)
        let area=try small.createPack(name:"public fixture",source:source,tiles:[PhoneRawTile(x:1,y:1)])
        try small.put("pinned",kind:0,source:source.id,bytes:Data(repeating:1,count:8),pin:area)
        try small.put("old",kind:0,source:source.id,bytes:Data(repeating:2,count:6))
        try small.put("recent",kind:1,source:source.id,bytes:Data(repeating:3,count:6))
        try require(small.get("old")==nil && small.get("pinned") != nil && small.get("recent") != nil)
        try small.clearAutomatic();try require(small.get("pinned") != nil && small.get("recent")==nil)
        let shared=try small.createPack(name:"shared",source:source,tiles:[PhoneRawTile(x:1,y:1)])
        try small.pinExisting("pinned",to:shared);try small.deletePack(area);try require(small.stats().savedBytes==8)
        do { try small.put("overflow",kind:0,source:source.id,bytes:Data(repeating:0,count:15),pin:shared);fatalError("quota not enforced") }
        catch PhoneMapCacheError.storageFull { }
        try require(!small.contains("overflow"))
        var handle:OpaquePointer?;precondition(sqlite3_open(test.appendingPathComponent("small.sqlite").path,&handle)==SQLITE_OK)
        precondition(sqlite3_exec(handle,"UPDATE resources SET crc=0 WHERE k='pinned'",nil,nil,nil)==SQLITE_OK);sqlite3_close(handle)
        try require(small.get("pinned")==nil);try require(small.packs().first!.ready==0)

        let cache=test.appendingPathComponent("maps",isDirectory:true),legacy=test.appendingPathComponent("legacy",isDirectory:true)
        let db=try PhoneMapDatabase(url:cache.appendingPathComponent("maps.sqlite"))
        let id=SHA256.hash(data:Data(source.prefix.utf8)).map { String(format:"%02x",$0) }.joined()
        let mapSource=PhoneMapSource(id:id,prefix:source.prefix,fetched:Date());try db.saveSource(mapSource)
        for x in [14552,14553] { for y in [6451,6452] {
            let file:URL
            let fixtures=ProcessInfo.processInfo.environment["MAP_TEST_FIXTURES"] ?? "build/support/map-fixtures"
            file=URL(fileURLWithPath:"\(fixtures)/\(x)-\(y).pbf")
            try db.put(PhoneRawTile(x:x,y:y).key(id),kind:0,source:id,bytes:Data(contentsOf:file))
        } }
        let store=PhoneTileStore(directory:cache,legacyDirectory:legacy),point=NavCoordinate(latitude:35.681236,longitude:139.767125)
        // Two noisy fixes along a known segment of the bundled public Tokyo tile.
        let roadSession = UUID()
        let firstRoad = MapLocationSample(latitude: 35.6801954, longitude: 139.7695601,
            course: 297.26, speed: 8, accuracy: 6, timestamp: Date())
        let initialRoadPose = await store.matchRoad(for: firstRoad, sequence: 1, session: roadSession)
        precondition(initialRoadPose == nil)
        try await Task.sleep(nanoseconds: 550_000_000)
        let nextRoad = MapLocationSample(latitude: 35.6802119, longitude: 139.7695208,
            course: 297.26, speed: 8, accuracy: 6, timestamp: Date())
        let roadPose = await store.matchRoad(for: nextRoad, sequence: 2, session: roadSession)
        precondition(roadPose?.count == 10)
        let pose = roadPose!
        let bearing = Int(pose[8]) + 256 * Int(pose[9])
        precondition(abs(bearing - 29726) < 100)
        let roadPoint = NavCoordinate(latitude: Double(Int32(bitPattern: pose.tileU32(0)))/1e7,
                                      longitude: Double(Int32(bitPattern: pose.tileU32(4)))/1e7)
        let rawPoint = NavCoordinate(latitude: nextRoad.latitude, longitude: nextRoad.longitude)
        precondition((3...6).contains(roadPoint.distance(to: rawPoint)))
        print("Phone cached road matching: projected position and forward bearing passed")
        let beforeWarm = try await store.stats()
        for width in [150, 400, 1000] {
            try await store.prepareCachedWindow(at: point, width: width, style: .retroPaper)
        }
        let afterWarm = try await store.stats()
        precondition(afterWarm.rawTiles == beforeWarm.rawTiles && afterWarm.renderedTiles == beforeWarm.renderedTiles + 30)
        try await store.prepareCachedWindow(at: point, width: 150, style: .retroPaper)
        let repeatedWarm = try await store.stats()
        precondition(repeatedWarm.renderedTiles == afterWarm.renderedTiles)
        var emptyStatus=Data(repeating:0,count:32);emptyStatus[0]=77;emptyStatus[1]=82;emptyStatus[2]=2
        emptyStatus[4]=150;emptyStatus[16]=128
        precondition(PhoneMapDemand(emptyStatus)!.emptyTileInventory)
        emptyStatus[16]=0;precondition(!PhoneMapDemand(emptyStatus)!.emptyTileInventory)
        emptyStatus[7]=1;emptyStatus[16]=128;precondition(!PhoneMapDemand(emptyStatus)!.emptyTileInventory)
        let plan=try await store.plan(at:point,width:150,theme:0,course:90,speed:15,route:[],online:false)
        precondition(plan.required.count==9 && !plan.ahead.isEmpty && plan.ordered.count<=16)
        precondition(Set(plan.ordered).count==plan.ordered.count)
        let surfacePlan=try await store.plan(at:point,width:150,theme:0,course:90,speed:15,route:[],online:false,surfaceOnly:true)
        precondition(surfacePlan.required.map(\.rawTiles) == plan.required.map(\.rawTiles))
        precondition(Set(surfacePlan.ordered).isDisjoint(with: plan.ordered))
        let surfaceKey=surfacePlan.required[0], normalKey=plan.required[0]
        precondition(surfaceKey.diskKey(id,surfaceOnly:true) != normalKey.diskKey(id))
        let surfacePreview=try await store.preview(at:point,width:150,theme:0,source:mapSource,online:false,generation:1,surfaceOnly:true)
        precondition(surfacePreview.preview && !surfacePreview.bytes.isEmpty)
        let surfaceTile=try await store.prepare(surfaceKey,source:mapSource,online:false,generation:1)
        precondition(surfaceTile.tile == surfaceKey && !surfaceTile.bytes.isEmpty)
        let same=try await store.plan(at:NavCoordinate(latitude:point.latitude+1e-8,longitude:point.longitude+1e-8),width:150,theme:0,course:90,speed:15,route:[],online:false)
        precondition(same.required==plan.required)
        var measurements:[[String:Int]]=[],images:[PhoneMapImage]=[]
        var prepared:[PhoneTileKey:PhoneMapImage]=[:]
        for key in plan.ordered {
            var image=try await store.prepare(key,source:mapSource,online:false,generation:7);image.id=UInt32(images.count+1)
            precondition(image.bytes.withUnsafeBytes { mini_phone_tile_validate($0.bindMemory(to:UInt8.self).baseAddress,image.bytes.count) })
            let hit=try await store.prepare(key,source:mapSource,online:false,generation:8)
            precondition(image.bytes==hit.bytes && hit.generation==8)
            measurements.append(["bytes":image.bytes.count,"prepare_ms_mac":image.prepareMs,"cache_ms_mac":hit.prepareMs])
            images.append(image);prepared[key]=image
        }
        let n=Double(plan.required[0].gridCount),shift=NavCoordinate(latitude:point.latitude,longitude:point.longitude+360/n)
        let shifted=PhoneTileKey.neighborhood(at:shift,reference:plan.required[0].referenceLatitude,width:150,theme:0,source:plan.required[0].source)
        precondition(shifted.filter { !plan.required.contains($0) }.count==3)
        let radar=PhoneTileKey(x:plan.required[0].x,y:plan.required[0].y,referenceLatitude:plan.required[0].referenceLatitude,width:150,theme:1,source:plan.required[0].source)
        precondition(radar.diskKey(id) != plan.required[0].diskKey(id))
        let radarImage=try await store.prepare(radar,source:mapSource,online:false,generation:7)
        precondition(radarImage.bytes != images[0].bytes)
        let rawCount = try await store.stats().rawTiles
        var styleImages = Set<Data>([images[0].bytes, radarImage.bytes])
        for theme: UInt8 in [2,3,4] {
            let key=PhoneTileKey(x:radar.x,y:radar.y,referenceLatitude:radar.referenceLatitude,width:150,theme:theme,source:radar.source)
            let image=try await store.prepare(key,source:mapSource,online:false,generation:11)
            let hit=try await store.prepare(key,source:mapSource,online:false,generation:12)
            precondition(image.bytes==hit.bytes && image.theme==theme)
            precondition(key.diskKey(id) != radar.diskKey(id))
            precondition(image.bytes.withUnsafeBytes { mini_phone_tile_validate($0.bindMemory(to:UInt8.self).baseAddress,image.bytes.count) })
            precondition(styleImages.insert(image.bytes).inserted)
        }
        let stylesStats = try await store.stats()
        precondition(stylesStats.rawTiles == rawCount)
        var previews:[[String:Int]]=[]
        for width in [150,400,1000] {
            let image=try await store.preview(at:point,width:width,theme:0,source:mapSource,online:false,generation:9)
            precondition(image.preview && image.bytes.withUnsafeBytes { mini_phone_tile_validate($0.bindMemory(to:UInt8.self).baseAddress,image.bytes.count) })
            var upload=PhoneMapUpload(image:image)
            precondition(upload.next(maximum:512)![19]==3)
            let cached=try await store.preview(at:point,width:width,theme:0,source:mapSource,online:false,generation:10)
            precondition(cached.bytes==image.bytes && cached.latitudeE7==image.latitudeE7 && cached.longitudeE7==image.longitudeE7)
            precondition(NavCoordinate(latitude:Double(image.latitudeE7)/1e7,longitude:Double(image.longitudeE7)/1e7).distance(to:point)<Double(width)*46/466)
            previews.append(["width":width,"bytes":image.bytes.count,"prepare_ms_mac":image.prepareMs,"cache_ms_mac":cached.prepareMs])
            var wireImage=image;wireImage.id=UInt32(width);wireImage.generation=width==150 ? 2:3
            var previewUpload=PhoneMapUpload(image:wireImage),previewWire=Data()
            while let packet=previewUpload.next(maximum:512) { previewWire.append(UInt8(truncatingIfNeeded:packet.count));previewWire.append(UInt8(packet.count>>8));previewWire.append(packet);previewUpload.acknowledge() }
            try previewWire.write(to:root.appendingPathComponent("swift-preview-\(width)-wire.bin"))
        }
        try JSONSerialization.data(withJSONObject:previews,options:[.prettyPrinted,.sortedKeys]).write(to:root.appendingPathComponent("preview-render-mac.json"))
        let far=NavCoordinate(latitude:36,longitude:140)
        do { try await store.prepareCachedWindow(at: far, width: 150, style: .retroPaper);fatalError("uncached window unexpectedly prepared") }
        catch PhoneMapCacheError.outsideSavedArea { }
        do { _ = try await store.plan(at:far,width:150,theme:0,course:0,speed:0,route:[],online:false);fatalError("offline miss fetched network") }
        catch PhoneMapCacheError.outsideSavedArea { }
        for width in [150,400,1000] { for latitude in [-84.9,0,35.7,84.9] {
            let ref=Int32((latitude*10).rounded())*1_000_000
            let west=PhoneTileKey.neighborhood(at:NavCoordinate(latitude:latitude,longitude:-180),reference:ref,width:width,theme:0,source:1)
            let east=PhoneTileKey.neighborhood(at:NavCoordinate(latitude:latitude,longitude:180),reference:ref,width:width,theme:0,source:1)
            precondition(Set(west)==Set(east) && west.count==9)
        } }
        let route=[point,NavCoordinate(latitude:point.latitude+0.001,longitude:point.longitude),NavCoordinate(latitude:point.latitude+0.001,longitude:point.longitude+0.002)]
        let target=PhoneTileStore.aheadCoordinate(point,course:180,speed:10,distance:160,route:route)!
        precondition(target.latitude>point.latitude && target.longitude>point.longitude)
        // Actual Swift packets consumed by C receiver, including BEGIN metadata.
        var wire=Data();let image=images[0];var lowMTU=PhoneMapUpload(image:image);precondition(lowMTU.next(maximum:32)==nil)
        for original in images.prefix(9) {
            var image=original;image.generation=2
            var upload=PhoneMapUpload(image:image)
            while let packet=upload.next(maximum:512) {
                precondition(packet.count<=512);wire.append(UInt8(truncatingIfNeeded:packet.count));wire.append(UInt8(packet.count>>8));wire.append(packet);upload.acknowledge()
            };precondition(upload.committed)
        }
        try wire.write(to:root.appendingPathComponent("swift-tiles-wire.bin"))
        try JSONSerialization.data(withJSONObject:measurements,options:[.prettyPrinted,.sortedKeys]).write(to:root.appendingPathComponent("tile-render-mac.json"))
        let entering=shifted.filter { !plan.required.contains($0) }
        let edge=try await entering.asyncBytes(store:store,source:mapSource,prepared:prepared)
        let report:[String:Int] = ["cold_nine_bytes": images.prefix(9).reduce(0){$0+$1.bytes.count},"ahead_blocks":plan.ahead.count,"ahead_bytes":images.dropFirst(9).reduce(0){$0+$1.bytes.count},"one_cell_new_blocks":entering.count,"one_cell_new_bytes":edge]
        try JSONSerialization.data(withJSONObject:report,options:[.prettyPrinted,.sortedKeys]).write(to:root.appendingPathComponent("tile-transfer-comparison.json"))
        print("SQLite LRU/pins/quota/CRC, offline-only hit/miss, grid jitter/date-line, route prefetch and R2 wire checks passed; timings are Mac-only")
    }
}

private extension Array where Element == PhoneTileKey {
    func asyncBytes(store:PhoneTileStore,source:PhoneMapSource,prepared:[PhoneTileKey:PhoneMapImage]) async throws -> Int {
        var count=0
        for key in self { if let image=prepared[key] { count+=image.bytes.count } else { let image=try await store.prepare(key,source:source,online:false,generation:2);count+=image.bytes.count } }
        return count
    }
}
