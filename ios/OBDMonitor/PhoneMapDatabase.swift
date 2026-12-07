import Foundation
import SQLite3

enum PhoneMapCacheError: LocalizedError {
    case database, outsideSavedArea, storageFull, oversizedArea, invalidData
    var errorDescription: String? {
        switch self {
        case .database: return "无法读取地图缓存"
        case .outsideSavedArea: return "此区域尚未离线保存"
        case .storageFull: return "离线地图空间不足，请删除不再需要的区域"
        case .oversizedArea: return "保存区域过大，请缩小范围"
        case .invalidData: return "地图数据不完整，将重新获取"
        }
    }
}
struct PhoneMapCacheStats {
    var automaticBytes = 0, savedBytes = 0, rawTiles = 0, renderedTiles = 0
}
struct PhoneMapSource: Codable, Equatable {
    let id: String, prefix: String, fetched: Date
}
struct PhoneOfflinePack: Identifiable {
    let id: String, name: String, source: PhoneMapSource, tiles: [PhoneRawTile]
    let ready: Int
    var complete: Bool { ready == tiles.count }
}
struct PhoneRawTile: Codable, Hashable {
    let x: Int, y: Int
    func key(_ source: String) -> String { "mvt/\(source)/14/\(x)/\(y)" }
}

/// Actor-owned SQLite connection. BLOB and index changes are one transaction;
/// pinned raw data survives automatic LRU eviction. Prepared images can always
/// be regenerated from a saved raw region without a network.
final class PhoneMapDatabase {
    private var db: OpaquePointer?
    private let automaticLimit: Int
    private let savedLimit: Int
    private let transient = unsafeBitCast(-1, to: sqlite3_destructor_type.self)
    init(url: URL, automaticLimit: Int = 128*1024*1024, savedLimit: Int = 256*1024*1024) throws {
        self.automaticLimit = automaticLimit;self.savedLimit = savedLimit
        try FileManager.default.createDirectory(at: url.deletingLastPathComponent(), withIntermediateDirectories: true)
        guard sqlite3_open_v2(url.path, &db, SQLITE_OPEN_CREATE|SQLITE_OPEN_READWRITE|SQLITE_OPEN_FULLMUTEX, nil) == SQLITE_OK else { throw PhoneMapCacheError.database }
        sqlite3_busy_timeout(db, 2000)
        try exec("PRAGMA foreign_keys=ON; PRAGMA auto_vacuum=INCREMENTAL; PRAGMA journal_mode=WAL; PRAGMA synchronous=NORMAL; PRAGMA journal_size_limit=4194304; PRAGMA wal_autocheckpoint=256;")
        try exec("""
        CREATE TABLE IF NOT EXISTS resources(k TEXT PRIMARY KEY,kind INTEGER NOT NULL,source TEXT NOT NULL,
          bytes INTEGER NOT NULL,crc INTEGER NOT NULL,atime REAL NOT NULL,data BLOB NOT NULL);
        CREATE INDEX IF NOT EXISTS resource_lru ON resources(atime);
        CREATE TABLE IF NOT EXISTS sources(id TEXT PRIMARY KEY,payload BLOB NOT NULL);
        CREATE TABLE IF NOT EXISTS packs(id TEXT PRIMARY KEY,name TEXT NOT NULL,source TEXT NOT NULL,
          manifest BLOB NOT NULL,created REAL NOT NULL);
        CREATE TABLE IF NOT EXISTS pins(pack TEXT REFERENCES packs(id) ON DELETE CASCADE,
          k TEXT REFERENCES resources(k) ON DELETE CASCADE,PRIMARY KEY(pack,k));
        PRAGMA user_version=2;
        """)
    }
    deinit { sqlite3_close(db) }
    private func exec(_ sql: String) throws { guard sqlite3_exec(db, sql, nil, nil, nil) == SQLITE_OK else { throw PhoneMapCacheError.database } }
    private func statement(_ sql: String) throws -> OpaquePointer {
        var p: OpaquePointer?;guard sqlite3_prepare_v2(db, sql, -1, &p, nil) == SQLITE_OK, let p else { throw PhoneMapCacheError.database };return p
    }
    private func text(_ p: OpaquePointer, _ index: Int32, _ value: String) { value.withCString { _ = sqlite3_bind_text(p,index,$0,-1,transient) } }
    private func blob(_ p: OpaquePointer, _ index: Int32, _ data: Data) { data.withUnsafeBytes { _ = sqlite3_bind_blob(p,index,$0.baseAddress,Int32(data.count),transient) } }
    private func data(_ p: OpaquePointer, _ index: Int32) -> Data {
        let n=Int(sqlite3_column_bytes(p,index));guard n>0, let bytes=sqlite3_column_blob(p,index) else { return Data() };return Data(bytes:bytes,count:n)
    }
    private func string(_ p: OpaquePointer, _ index: Int32) -> String { String(cString: sqlite3_column_text(p,index)) }
    private func scalar(_ sql: String) throws -> Int {
        let p=try statement(sql);defer { sqlite3_finalize(p) };guard sqlite3_step(p)==SQLITE_ROW else { throw PhoneMapCacheError.database };return Int(sqlite3_column_int64(p,0))
    }
    func contains(_ key: String) throws -> Bool {
        let p=try statement("SELECT 1 FROM resources WHERE k=?");defer { sqlite3_finalize(p) };text(p,1,key);return sqlite3_step(p)==SQLITE_ROW
    }
    func remove(_ key: String) throws {
        let p=try statement("DELETE FROM resources WHERE k=?");defer { sqlite3_finalize(p) };text(p,1,key);guard sqlite3_step(p)==SQLITE_DONE else { throw PhoneMapCacheError.database }
    }
    func get(_ key: String) throws -> Data? {
        let p=try statement("SELECT bytes,crc,data FROM resources WHERE k=?");defer { sqlite3_finalize(p) };text(p,1,key)
        guard sqlite3_step(p)==SQLITE_ROW else { return nil }
        let bytes=data(p,2)
        guard bytes.count==sqlite3_column_int64(p,0), UInt32(truncatingIfNeeded: sqlite3_column_int64(p,1))==PhoneMapStore.crc32(bytes) else { try remove(key);return nil }
        let touch=try statement("UPDATE resources SET atime=? WHERE k=?");defer { sqlite3_finalize(touch) }
        sqlite3_bind_double(touch,1,Date().timeIntervalSince1970);text(touch,2,key);guard sqlite3_step(touch)==SQLITE_DONE else { throw PhoneMapCacheError.database };return bytes
    }
    func put(_ key: String, kind: Int, source: String, bytes: Data, pin: String? = nil) throws {
        guard !bytes.isEmpty, bytes.count <= 2_097_152 else { throw PhoneMapCacheError.invalidData }
        try exec("BEGIN IMMEDIATE")
        do {
            let p=try statement("INSERT INTO resources(k,kind,source,bytes,crc,atime,data) VALUES(?,?,?,?,?,?,?) ON CONFLICT(k) DO UPDATE SET kind=excluded.kind,bytes=excluded.bytes,crc=excluded.crc,atime=excluded.atime,data=excluded.data")
            defer { sqlite3_finalize(p) };text(p,1,key);sqlite3_bind_int(p,2,Int32(kind));text(p,3,source)
            sqlite3_bind_int64(p,4,Int64(bytes.count));sqlite3_bind_int64(p,5,Int64(PhoneMapStore.crc32(bytes)));sqlite3_bind_double(p,6,Date().timeIntervalSince1970);blob(p,7,bytes)
            guard sqlite3_step(p)==SQLITE_DONE else { throw PhoneMapCacheError.database }
            if let pin { try pinResource(key, to: pin) }
            guard try scalar("SELECT COALESCE(SUM(bytes),0) FROM resources WHERE EXISTS(SELECT 1 FROM pins WHERE pins.k=resources.k)") <= savedLimit else { throw PhoneMapCacheError.storageFull }
            try exec("COMMIT")
        } catch { try? exec("ROLLBACK");throw error }
        try trim()
    }
    private func pinResource(_ key: String, to pack: String) throws {
        let p=try statement("INSERT OR IGNORE INTO pins(pack,k) VALUES(?,?)");defer { sqlite3_finalize(p) };text(p,1,pack);text(p,2,key)
        guard sqlite3_step(p)==SQLITE_DONE else { throw PhoneMapCacheError.database }
    }
    func pinExisting(_ key: String, to pack: String) throws {
        guard try contains(key) else { throw PhoneMapCacheError.invalidData }
        try exec("BEGIN IMMEDIATE")
        do { try pinResource(key,to:pack)
            guard try scalar("SELECT COALESCE(SUM(bytes),0) FROM resources WHERE EXISTS(SELECT 1 FROM pins WHERE pins.k=resources.k)") <= savedLimit else { throw PhoneMapCacheError.storageFull }
            try exec("COMMIT")
        } catch { try? exec("ROLLBACK");throw error }
    }
    func verified(_ key: String) throws -> Bool {
        let p=try statement("SELECT kind FROM resources WHERE k=?");defer { sqlite3_finalize(p) };text(p,1,key)
        return sqlite3_step(p)==SQLITE_ROW && sqlite3_column_int(p,0)==2
    }
    func markVerified(_ key: String) throws {
        let p=try statement("UPDATE resources SET kind=2 WHERE k=? AND kind=0");defer { sqlite3_finalize(p) };text(p,1,key)
        guard sqlite3_step(p)==SQLITE_DONE else { throw PhoneMapCacheError.database }
    }
    func trim() throws {
        var total=try scalar("SELECT COALESCE(SUM(bytes),0) FROM resources WHERE NOT EXISTS(SELECT 1 FROM pins WHERE pins.k=resources.k)")
        guard total>automaticLimit else { return }
        let p=try statement("SELECT k,bytes FROM resources WHERE NOT EXISTS(SELECT 1 FROM pins WHERE pins.k=resources.k) ORDER BY atime,k");defer { sqlite3_finalize(p) }
        var victims: [(String,Int)] = []
        while total>automaticLimit && sqlite3_step(p)==SQLITE_ROW { let size=Int(sqlite3_column_int64(p,1));victims.append((string(p,0),size));total-=size }
        for (key,_) in victims { try remove(key) }
    }
    func clearAutomatic() throws {
        try exec("DELETE FROM resources WHERE NOT EXISTS(SELECT 1 FROM pins WHERE pins.k=resources.k)")
        try exec("PRAGMA wal_checkpoint(TRUNCATE); PRAGMA incremental_vacuum;")
    }
    func saveSource(_ source: PhoneMapSource) throws {
        let p=try statement("INSERT OR REPLACE INTO sources(id,payload) VALUES(?,?)");defer { sqlite3_finalize(p) };text(p,1,source.id);blob(p,2,try JSONEncoder().encode(source));guard sqlite3_step(p)==SQLITE_DONE else { throw PhoneMapCacheError.database }
    }
    func sources() throws -> [PhoneMapSource] {
        let p=try statement("SELECT payload FROM sources");defer { sqlite3_finalize(p) };var out:[PhoneMapSource]=[]
        while sqlite3_step(p)==SQLITE_ROW { if let s=try? JSONDecoder().decode(PhoneMapSource.self,from:data(p,0)) { out.append(s) } };return out.sorted { $0.fetched>$1.fetched }
    }
    func createPack(name: String, source: PhoneMapSource, tiles: [PhoneRawTile]) throws -> String {
        let id=UUID().uuidString;let p=try statement("INSERT INTO packs(id,name,source,manifest,created) VALUES(?,?,?,?,?)");defer { sqlite3_finalize(p) }
        text(p,1,id);text(p,2,name);text(p,3,source.id);blob(p,4,try JSONEncoder().encode(tiles));sqlite3_bind_double(p,5,Date().timeIntervalSince1970)
        guard sqlite3_step(p)==SQLITE_DONE else { throw PhoneMapCacheError.database };return id
    }
    func packs() throws -> [PhoneOfflinePack] {
        let known=try sources();let p=try statement("SELECT p.id,p.name,p.source,p.manifest,(SELECT COUNT(*) FROM pins WHERE pack=p.id) FROM packs p ORDER BY p.created DESC")
        defer { sqlite3_finalize(p) };var out:[PhoneOfflinePack]=[]
        while sqlite3_step(p)==SQLITE_ROW {
            guard let source=known.first(where: { $0.id==string(p,2) }), let tiles=try? JSONDecoder().decode([PhoneRawTile].self,from:data(p,3)) else { continue }
            out.append(PhoneOfflinePack(id:string(p,0),name:string(p,1),source:source,tiles:tiles,ready:Int(sqlite3_column_int64(p,4))))
        };return out
    }
    func deletePack(_ id: String) throws {
        let p=try statement("DELETE FROM packs WHERE id=?");defer { sqlite3_finalize(p) };text(p,1,id);guard sqlite3_step(p)==SQLITE_DONE else { throw PhoneMapCacheError.database };try trim()
    }
    func stats() throws -> PhoneMapCacheStats {
        PhoneMapCacheStats(automaticBytes:try scalar("SELECT COALESCE(SUM(bytes),0) FROM resources WHERE NOT EXISTS(SELECT 1 FROM pins WHERE pins.k=resources.k)"),
            savedBytes:try scalar("SELECT COALESCE(SUM(bytes),0) FROM resources WHERE EXISTS(SELECT 1 FROM pins WHERE pins.k=resources.k)"),
            rawTiles:try scalar("SELECT COUNT(*) FROM resources WHERE kind IN (0,2)"),renderedTiles:try scalar("SELECT COUNT(*) FROM resources WHERE kind=1"))
    }
}
