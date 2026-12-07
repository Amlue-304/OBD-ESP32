import Foundation
func check(_ value: @autoclosure () -> Bool, _ name: String) { precondition(value(), name) }
let raw = """
{"code":"Ok","waypoints":[{"distance":2},{"distance":3}],"routes":[{"distance":333,"duration":60,"legs":[{"steps":[
{"name":"A","duration":20,"geometry":{"coordinates":[[139.0,35.0],[139.0,35.001]]},"maneuver":{"type":"depart","modifier":"straight"}},
{"name":"B","duration":20,"geometry":{"coordinates":[[139.0,35.001],[139.001,35.001]]},"maneuver":{"type":"turn","modifier":"right"}},
{"name":"C","duration":20,"geometry":{"coordinates":[[139.001,35.001],[139.001,35.002]]},"maneuver":{"type":"turn","modifier":"left"}},
{"name":"Goal","duration":0,"geometry":{"coordinates":[[139.001,35.002]]},"maneuver":{"type":"arrive"}}
]}]}]}
"""
let route = try NavRouteService.decode(Data(raw.utf8))
check(route.points.count == 4 && route.steps.map(\.index) == [0,1,2,3], "step anchors")
check(route.steps.map(\.turn) == [0,2,1,9], "turn mapping")
check(route.displayPoints == route.points, "protected turns remain")
let now = Date(timeIntervalSince1970: 10000)
func sample(_ lat: Double, _ lon: Double, _ seconds: Double, heading: Double = 0, accuracy: Double = 8) -> MapLocationSample {
    MapLocationSample(latitude: lat, longitude: lon, course: heading, speed: 10, accuracy: accuracy, timestamp: now.addingTimeInterval(seconds))
}
var tracker = NavProgressTracker()
var g = tracker.update(sample(35,139,0), route: route, now: now)
check(g.turn == 2 && g.nextMeters > 100 && !g.paused, "upcoming right turn at departure")
let afterRight = route.postTurnMapPoint(for: g)!
check(afterRight.longitude > 139 && abs(afterRight.latitude - 35.001) < 0.00001,
      "150-metre map warm point follows the next road after the right turn")
check(route.postTurnMapPoint(for: NavGuidance(turn: 2, nextMeters: 501, paused: false, maneuverID: g.maneuverID)) == nil,
      "distant turns do not warm close maps")
check(route.postTurnMapPoint(for: NavGuidance(turn: 2, nextMeters: 50, offRoute: true, paused: false, maneuverID: g.maneuverID)) == nil,
      "off-route guidance does not warm a stale turn")
let firstManeuver = g.maneuverID
check(firstManeuver != 0, "navigation identifies the upcoming maneuver")
g = tracker.update(sample(35.0009,139,10), route: route, now: now.addingTimeInterval(10))
check(g.turn == 2 && g.nextMeters < 15, "turn held immediately before intersection")
check(g.maneuverID == firstManeuver, "distance updates retain the same maneuver identity")
g = tracker.update(sample(35.001,139.0002,12,heading:90), route: route, now: now.addingTimeInterval(12))
check(g.turn == 1 && !g.offRoute, "next turn after intersection")
check(g.maneuverID != firstManeuver, "the next maneuver has an independent identity")
let sameTurnRoute = NavRoute(points:route.points,displayPoints:route.displayPoints,cumulative:route.cumulative,
                             displayCumulative:route.displayCumulative,
                             steps:route.steps.map { NavStep(index:$0.index,turn:$0.turn == 2 ? 1 : $0.turn,name:$0.name,seconds:$0.seconds) },
                             meters:route.meters,seconds:route.seconds)
var sameTurnTracker = NavProgressTracker()
let firstLeft = sameTurnTracker.update(sample(35.0005,139,0),route:sameTurnRoute,now:now)
let secondLeft = sameTurnTracker.update(sample(35.001,139.0002,8,heading:90),route:sameTurnRoute,now:now.addingTimeInterval(8))
check(firstLeft.turn == 1 && secondLeft.turn == 1 && firstLeft.maneuverID != secondLeft.maneuverID, "consecutive left turns retain distinct stable tokens")
let before = tracker.progress
_ = tracker.update(sample(35.001,139.0001,11,heading:90), route: route, now: now.addingTimeInterval(12))
check(tracker.progress == before, "duplicate/out of order source cannot advance")
g = tracker.update(sample(35.001,139.0002,12), route: route, now: now.addingTimeInterval(20))
check(g.paused, "stale source pauses")
g = tracker.update(sample(35.001,139.0005,21,heading:90,accuracy:45), route: route, now: now.addingTimeInterval(21))
check(g.paused, "poor accuracy pauses guidance")
for t in [22.0,25,29] { g = tracker.update(sample(35.01,139.01,t), route: route, now: now.addingTimeInterval(t)) }
check(g.offRoute, "off-route needs multiple fresh samples over time")
check(tracker.progress == before, "off-route never advances along distant route")
var arrival = NavProgressTracker()
_ = arrival.update(sample(35,139,0), route: route, now: now)
_ = arrival.update(sample(35.001,139,10), route: route, now: now.addingTimeInterval(10))
_ = arrival.update(sample(35.001,139.001,20,heading:90), route: route, now: now.addingTimeInterval(20))
g = arrival.update(sample(35.002,139.001,30), route: route, now: now.addingTimeInterval(30))
check(!g.arrived, "arrival requires two source fixes")
g = arrival.update(sample(35.002,139.001,31), route: route, now: now.addingTimeInterval(31))
check(g.arrived && g.remainingMeters < 1, "arrival near actual endpoint")
var reversed = NavProgressTracker()
for t in [0.0,3,7] { g = reversed.update(sample(35.0002,139,t,heading:180), route: route, now: now.addingTimeInterval(t)) }
check(g.offRoute, "wrong direction cannot silently advance")
let all = NavWire.upload(route, id: 42, surfaceOnly: true)
check(all.count == 5 && all.allSatisfy { $0.count == 20 }, "default ATT bounded packets")
check(all[0][0] == 0x4e && all[0][1] == 0 && all.last![1] == 3, "probe/begin/commit")
let guide = NavWire.guidance(NavGuidance(turn:2,nextMeters:99,remainingMeters:333,remainingSeconds:60,paused:false), id:42, sequence:65535)
check(guide.count == 20 && guide[6] == 1 && guide[7] == 2 && guide[8] == 99, "guidance layout")
var transfer = NavTransfer();transfer.replace(all);let old = transfer.generation
transfer.replace([NavWire.frame(5)]);transfer.acknowledge(generation:old)
check(transfer.index == 0, "late ACK cannot consume replacement queue")
transfer.acknowledge(generation:transfer.generation);check(transfer.next == nil, "ACK consumes exactly one")
transfer.replace(all)
let interrupted = transfer.generation
transfer.acknowledge(generation: interrupted)
transfer.retryAfterWriteError()
transfer.acknowledge(generation: interrupted)
check(transfer.index == 0 && !transfer.failed, "sync error replays the route and ignores the old ACK")
transfer.retryAfterWriteError()
check(transfer.failed && transfer.next == nil, "permanent sync error stops writes")
transfer.replace(all)
check(!transfer.failed && transfer.next != nil, "the next route or reconnect can sync again")
for modified in [raw.replacingOccurrences(of:"\"distance\":2",with:"\"distance\":200"), raw.replacingOccurrences(of:"\"code\":\"Ok\"",with:"\"code\":\"NoRoute\""),raw.replacingOccurrences(of:"139.001,35.002",with:"139.001,95.002")] {
    do { _ = try NavRouteService.decode(Data(modified.utf8));preconditionFailure("bad data accepted") } catch {}
}
for (status, body, expected) in [(400, #"{"code":"NoSegment"}"#, "附近没有匹配"),
                                 (400, #"{"code":"NoRoute"}"#, "找不到可通行"),
                                 (429, "", "太频繁"), (503, "", "服务暂不可用")] {
    do {
        _ = try NavRouteService.decodeResponse(Data(body.utf8), status: status)
        preconditionFailure("HTTP failure accepted as a route")
    } catch {
        check(error.localizedDescription.contains(expected), "report the actual planning failure")
    }
}
let testURL = try NavRouteService.url(from:route.points[0],to:route.points.last!)
check(testURL.absoluteString.removingPercentEncoding!.contains("139.0000000,35.0000000"), "longitude first / POSIX formatting")
let avoidingURL = try NavRouteService.url(from: route.points[0], to: route.points.last!, preference: .avoidMotorways)
let json = URLComponents(url: avoidingURL, resolvingAgainstBaseURL: false)!.queryItems!.first { $0.name == "json" }!.value!
let options = try JSONSerialization.jsonObject(with: Data(json.utf8)) as! [String: Any]
let costing = options["costing_options"] as? [String: [String: Double]]
check(avoidingURL.host == "valhalla1.openstreetmap.de" && costing?["auto"]?["use_highways"] == 0 &&
      costing?["auto"]?["use_distance"] == 0 && costing?["auto"]?["maneuver_penalty"] == 20 &&
      costing?["auto"]?["service_penalty"] == 30 && options["alternates"] as? Int == 2,
      "avoidance asks for time-weighted alternate routes with turn and service-road penalties")
check(testURL.host == "routing.openstreetmap.de", "standard mode preserves the existing service")
let surface = raw.replacingOccurrences(of: #""maneuver":"#, with: #""intersections":[{}],"maneuver":"#)
let acceptedSurface = try NavRouteService.decodeResponse(Data(surface.utf8), status: 200, preference: .avoidMotorways)
check(acceptedSurface.points == route.points, "verified surface route uses the existing guidance format")
let surfaceRoute = (try JSONSerialization.jsonObject(with: Data(surface.utf8)) as! [String: Any])["routes"] as! [[String: Any]]
let motorway = surface.replacingOccurrences(of: "[{}]", with: #"[{"classes":["motorway"]}]"#)
let motorwayRoute = (try JSONSerialization.jsonObject(with: Data(motorway.utf8)) as! [String: Any])["routes"] as! [[String: Any]]
let unverifiedRoute = (try JSONSerialization.jsonObject(with: Data(raw.utf8)) as! [String: Any])["routes"] as! [[String: Any]]
func alternateFixture(_ candidates: [([String: Any], Double)]) throws -> Data {
    var response = try JSONSerialization.jsonObject(with: Data(surface.utf8)) as! [String: Any]
    response["routes"] = candidates.map { candidate, meters in
        var value = candidate
        value["distance"] = meters
        return value
    }
    return try JSONSerialization.data(withJSONObject: response)
}
let bestSurface = try NavRouteService.decodeResponse(try alternateFixture([
    (surfaceRoute[0], 500), (motorwayRoute[0], 200), (surfaceRoute[0], 400)
]), status: 200, preference: .avoidMotorways)
check(bestSurface.meters == 400, "distance breaks a tie between equally suitable surface routes")
func scoredCandidate(meters: Double, seconds: Double, ref: String?, turn: Bool) -> [String: Any] {
    var route = surfaceRoute[0]
    var legs = route["legs"] as! [[String: Any]]
    var steps = legs[0]["steps"] as! [[String: Any]]
    steps[0]["ref"] = ref
    steps[0]["distance"] = meters
    if !turn {
        var maneuver = steps[1]["maneuver"] as! [String: Any]
        maneuver["modifier"] = "straight"
        steps[1]["maneuver"] = maneuver
    }
    legs[0]["steps"] = steps
    route["legs"] = legs
    route["duration"] = seconds
    return route
}
let local = scoredCandidate(meters: 1500, seconds: 190, ref: nil, turn: true)
let arterial = scoredCandidate(meters: 1750, seconds: 205, ref: "4", turn: false)
let lengthy = scoredCandidate(meters: 3000, seconds: 420, ref: "4", turn: false)
let preferredArterial = try NavRouteService.decode(try alternateFixture([(local, 1500), (arterial, 1750)]), preference: .avoidMotorways)
check(preferredArterial.meters == 1750, "a nearby numbered main road with fewer turns beats the short local-road route")
let boundedArterial = try NavRouteService.decode(try alternateFixture([(local, 1500), (lengthy, 3000)]), preference: .avoidMotorways)
check(boundedArterial.meters == 1500, "a long numbered-road detour does not override travel time")
let afterUnverified = try NavRouteService.decodeResponse(try alternateFixture([
    (unverifiedRoute[0], 100), (surfaceRoute[0], 400)
]), status: 200, preference: .avoidMotorways)
check(afterUnverified.meters == 400, "an unverified first candidate does not hide a valid surface alternate")
do {
    _ = try NavRouteService.decodeResponse(try alternateFixture([
        (motorwayRoute[0], 200), (unverifiedRoute[0], 300)
    ]), status: 200, preference: .avoidMotorways)
    preconditionFailure("motorway-only alternatives accepted")
} catch NavFailure.noMotorwayFreeRoute {}
var comparison = NavRouteComparison(origin: route.points[0], results: [
    .avoidMotorways: .success(acceptedSurface), .standard: .success(route)
])
check(comparison.available.map(\.preference) == [.avoidMotorways, .standard], "both routes are displayed in mode order")
check(comparison.chosenRoute(near: route.points[0]) == nil, "a preview never chooses a route automatically")
comparison.select(.standard)
check(comparison.chosenRoute(near: route.points[0])?.preference == .standard, "normal mode survives explicit selection")
comparison.select(.avoidMotorways)
check(comparison.chosenRoute(near: route.points[0])?.preference == .avoidMotorways, "changing selection preserves the alternate mode for rerouting")
check(comparison.chosenRoute(near: route.points.last!) == nil, "a moved origin cannot start a stale preview")
var partialComparison = NavRouteComparison(origin: route.points[0], results: [
    .avoidMotorways: .failure(.noMotorwayFreeRoute), .standard: .success(route)
])
partialComparison.select(.avoidMotorways)
check(partialComparison.available.map(\.preference) == [.standard] && partialComparison.selection == nil, "a failed option cannot trigger a fallback")
partialComparison.select(.standard)
check(partialComparison.chosenRoute(near: route.points[0])?.preference == .standard, "a successful option remains selectable")
for rejected in [raw,
                 surface.replacingOccurrences(of: "[{}]", with: #"[{"classes":["motorway"]}]"#),
                 surface.replacingOccurrences(of: "[{}]", with: #"[{"classes":["motorway_link"]}]"#)] {
    do {
        _ = try NavRouteService.decodeResponse(Data(rejected.utf8), status: 200, preference: .avoidMotorways)
        preconditionFailure("unverified or motorway route accepted")
    } catch NavFailure.noMotorwayFreeRoute {}
}
do {
    _ = try NavRouteService.decodeResponse(Data(#"{"error_code":442}"#.utf8), status: 400, preference: .avoidMotorways)
    preconditionFailure("no path returned a route")
} catch NavFailure.noMotorwayFreeRoute {}
var line:[NavCoordinate]=[]
for i in 0..<1000 { line.append(NavCoordinate(latitude:35+Double(i)*0.000001,longitude:139)) }
let reduced = NavRouteService.simplifiedIndices(line,protected:[0,500,999],tolerance:3)
check(reduced == [0,500,999], "simplification keeps maneuver anchors")
let half = NavRouteCut(progress: route.cumulative[1] / 2, cumulative: route.displayCumulative)
check(half.segment == 0 && half.fraction == 2048, "cut advances continuously on the current segment")
let intersection = NavRouteCut(progress: route.cumulative[1], cumulative: route.displayCumulative)
check(intersection.segment == 1 && intersection.fraction == 0, "reaching a vertex drops the preceding segment")
let finish = NavRouteCut(progress: route.length, cumulative: route.displayCumulative)
check(finish.segment == 2 && finish.fraction == 4095, "finish consumes the final segment")
let enhanced = NavWire.guidance(NavGuidance(turn: 1, nextMeters: 72, remainingMeters: 140,
                                          remainingSeconds: 44, paused: false, cut: half),
                                id: 42, sequence: 1, version: 2)
check(enhanced[1] == 6 && enhanced.count == 20, "progress guidance fits the original characteristic limit")
let numberedGuide = NavGuidance(turn:1,nextMeters:72,remainingMeters:140,remainingSeconds:44,paused:false,cut:half,maneuverID:4095)
let numbered = NavWire.guidance(numberedGuide,id:42,sequence:4,version:4)
let numberedLegacy = NavWire.guidance(numberedGuide,id:42,sequence:4,version:3)
check(numbered.count == 20 && numbered[1] == 7 && numbered[6] == 33 && numbered[19] == 255, "N4 packs maneuver and cut in the same 20 bytes")
check(numberedLegacy[1] == 6 && numberedLegacy[6] == 1 && numberedLegacy[19] == 0, "older receivers retain the unchanged N2/N3 layout")
let numberedNoCut = NavWire.guidance(NavGuidance(turn:7,nextMeters:100,remainingMeters:140,remainingSeconds:604800,paused:false,maneuverID:1),id:42,sequence:5,version:4)
let numberedApproach = NavWire.guidance(NavGuidance(paused:true,waitingToJoin:true,approachMeters:82,maneuverID:2),id:42,sequence:6,version:4)
check(numberedNoCut[1] == 7 && numberedNoCut[6] == 1 && numberedApproach[6] == 25, "N4 distinguishes cut, no-cut and approach flags")
check(NavWire.guidance(NavGuidance(maneuverID:0),id:42,sequence:1,version:4)[1] == 4, "unnumbered guidance remains backward compatible")
var retry = NavRerouteRetry()
let offRoute = NavGuidance(offRoute: true, paused: false)
check(!retry.startIfDue(at: 0, guidance: NavGuidance(offRoute: true), fix: sample(35.0014,139,5)), "paused guidance cannot trigger network routing")
check(!retry.startIfDue(at: 1, guidance: NavGuidance(arrived: true, paused: false), fix: sample(35.0014,139,5)), "arrival cannot trigger network routing")
check(retry.startIfDue(at: 4, guidance: offRoute, fix: sample(35.0014,139,5)), "the first confirmed deviation can request a route immediately")
for (failAt, againAt) in [(5.0,10.0), (11,21), (22,42), (43,73)] {
    retry.failed(at: failAt)
    check(!retry.startIfDue(at: againAt - 0.01, guidance: offRoute, fix: sample(35.0014,139,5)), "network errors are throttled")
    check(retry.startIfDue(at: againAt, guidance: offRoute, fix: sample(35.0014,139,5)), "retry continues past the old three-attempt cap")
}
retry.matched(at: 74)
check(retry.startIfDue(at: 79, guidance: offRoute, fix: sample(35.0014,139,5)), "rejoining clears the accumulated delay")
var missedTurn = NavProgressTracker()
_ = missedTurn.update(sample(35.0009,139,0), route: route, now: now)
for t in [1.0,4,7] {
    g = missedTurn.update(sample(35.0014,139,t), route: route, now: now.addingTimeInterval(t))
    check(!g.offRoute && !g.paused && g.turn == 2, "short deviation preserves the last reliable prompt")
}
g = missedTurn.update(sample(35.0014,139,8), route: route, now: now.addingTimeInterval(8))
check(g.offRoute && !g.paused, "continuing straight past a required turn triggers a reroute")
g = missedTurn.update(sample(35.001,139.0002,9,heading:90), route: route, now: now.addingTimeInterval(9))
check(g.offRoute && g.paused, "a single intersection match cannot cancel a confirmed deviation")
g = missedTurn.update(sample(35.001,139.0003,10,heading:90), route: route, now: now.addingTimeInterval(10))
check(!g.offRoute && !g.paused && g.cut?.segment == 1, "confirmed rejoin resumes forward progress")

let replacement = try NavRouteService.decode(Data(raw
    .replacingOccurrences(of: "[139.0,35.0],[139.0,35.001]", with: "[139.0,35.0014],[139.0,35.0017]")
    .replacingOccurrences(of: "[139.0,35.001],[139.001,35.001]", with: "[139.0,35.0017],[139.001,35.0017]")
    .replacingOccurrences(of: "[139.001,35.001],[139.001,35.002]", with: "[139.001,35.0017],[139.001,35.002]").utf8))
var tripRetry = NavRerouteRetry()
var tripTracker = NavProgressTracker()
_ = tripTracker.update(sample(35.0009,139,0), route: route, now: now)
for t in [1.0,4,8] {
    g = tripTracker.update(sample(35.0014,139,t), route: route, now: now.addingTimeInterval(t))
}
check(tripRetry.startIfDue(at: 8, guidance: g, fix: sample(35.0014,139,5)), "first miss starts replacement")
tripTracker = NavProgressTracker(deviationGraceUntil: now.addingTimeInterval(21))
g = tripTracker.update(sample(35.0014,139,9), route: replacement, now: now.addingTimeInterval(9))
check(!g.paused && !g.offRoute, "replacement activates from the current position")
tripRetry.replacementAccepted(at: 9, fix: sample(35.0014,139,9))
var screen = NavTransfer()
screen.replace(NavWire.upload(replacement, id: 43))
for t in [10.0,13,17] {
    g = tripTracker.update(sample(35.002,139,t), route: replacement, now: now.addingTimeInterval(t))
}
check(!g.offRoute && !tripRetry.startIfDue(at: 17, guidance: offRoute, fix: sample(35.002,139,17)), "new route has a separate observation period")
for t in [22.0,25,29] { g = tripTracker.update(sample(35.002,139,t), route: replacement, now: now.addingTimeInterval(t)) }
check(screen.next != nil && tripRetry.startIfDue(at: 29, guidance: g, fix: sample(35.002,139,29)), "confirmed later deviation can reroute during an unfinished upload")
tripRetry.failed(at: 30)
check(!tripRetry.startIfDue(at: 34, guidance: g, fix: sample(35.002,139,34)), "failed second route is throttled")
check(tripRetry.startIfDue(at: 35, guidance: g, fix: sample(35.002,139,35)), "second reroute retries without restarting the trip")
var protectedRetry = NavRerouteRetry()
protectedRetry.replacementAccepted(at: 100, fix: sample(35,139,100))
for t in [101.0,105,110] { protectedRetry.matched(at: t) }
check(!protectedRetry.startIfDue(at: 119.9, guidance: offRoute, fix: sample(35.001,139,119)), "good samples cannot shorten success cooldown")
check(!protectedRetry.startIfDue(at: 120, guidance: offRoute, fix: sample(35.00001,139,120)), "stationary jitter cannot replace a just accepted route")
check(protectedRetry.startIfDue(at: 120, guidance: offRoute, fix: sample(35.001,139,120)), "real movement and sustained deviation can replace it later")
protectedRetry.replacementAccepted(at: 121, fix: sample(35.001,139,121))
protectedRetry.matched(at: 122)
check(!protectedRetry.startIfDue(at: 160.9, guidance: offRoute, fix: sample(35.002,139,160)), "rapid successful replacements back off independently")
check(protectedRetry.startIfDue(at: 161, guidance: offRoute, fix: sample(35.002,139,161)), "backoff does not disable future automatic reroutes")
var startingAway = NavProgressTracker(waitForInitialRoad: true)
for t in [0.0,3,6,12,18] {
    g = startingAway.update(sample(35,139.0009,t), route: route, now: now.addingTimeInterval(t))
    check(g.waitingToJoin && g.paused && !g.offRoute, "stationary off-road start never loops into rerouting")
}
let approachPacket = NavWire.guidance(g, id: 42, sequence: 3, version: 3)
let legacyApproach = NavWire.guidance(g, id: 42, sequence: 3, version: 2)
check(g.approachMeters.map { (80...85).contains($0) } == true, "approach distance is to the route start")
check(approachPacket[1] == 4 && approachPacket[6] == 25 && approachPacket[8] == 82, "N3 sends approach and distance")
check(legacyApproach[6] == 9, "older receiver still gets the compatible pause flag")
g = startingAway.update(sample(35.0003,139,19), route: route, now: now.addingTimeInterval(19))
check(!g.waitingToJoin && !g.paused && !g.offRoute, "driving onto the route starts guidance")
var departedElsewhere = NavProgressTracker(waitForInitialRoad: true)
_ = departedElsewhere.update(sample(35,139.0009,0), route: route, now: now)
for t in [2.0,5,9] {
    g = departedElsewhere.update(sample(35,139.0015,t), route: route, now: now.addingTimeInterval(t))
}
check(g.offRoute && !g.waitingToJoin, "leaving the origin without joining still allows rerouting")
var unmatched = NavRerouteRetry()
unmatched.waitForMovement(from: NavCoordinate(latitude: 35, longitude: 139), at: 10)
check(!unmatched.startIfDue(at: 100, guidance: offRoute, fix: sample(35,139.00005,100)), "stationary jitter does not repeat an unusable route")
check(unmatched.startIfDue(at: 101, guidance: offRoute, fix: sample(35,139.0005,101)), "movement permits another route request")
var separated = NavProgressTracker()
for t in [0.0,2,18] { g = separated.update(sample(35.01,139.01,t), route: route, now: now.addingTimeInterval(t)) }
check(!g.offRoute && g.paused, "separated misses across a GPS outage do not trigger a reroute")
let fixtureDir = ProcessInfo.processInfo.environment["NAV_TEST_OUTPUT"] ?? "build/host/navigation"
try (all.reduce(Data(), +) + guide + enhanced + approachPacket + numbered + numberedNoCut + numberedApproach).write(to:URL(fileURLWithPath:"\(fixtureDir)/cross-language.bin"))
if CommandLine.arguments.count > 1 {
    let data = try Data(contentsOf:URL(fileURLWithPath:CommandLine.arguments[1]))
    let preference: NavRoutePreference = CommandLine.arguments.dropFirst(2).first == "--avoid-motorways" ? .avoidMotorways : .standard
    let real = try NavRouteService.decode(data, preference: preference)
    print("Public route: \(real.points.count) raw / \(real.displayPoints.count) display points, \(real.steps.count) maneuvers, \(Int(real.meters))m")
    try NavWire.upload(real,id:43).reduce(Data(),+).write(to:URL(fileURLWithPath:"\(fixtureDir)/public-route-frames.bin"))
}
print("Navigation: route preferences, motorway rejection, parsing/limits, maneuver anchors, progress/turn timing, off-route/wrong-way, arrival, simplification and wire replay passed")
var health = MapLocationHealth()
health.observe([sample(35,139,0)], newerThan: nil, at: now)
health.observe([sample(35,139,0),sample(35,139,1,accuracy:70),sample(35,139,-10)], newerThan: now, at: now.addingTimeInterval(1))
check(health.callbacks == 2 && health.accepted == 1 && health.inaccurate == 1 && health.expired == 1 && health.outOfOrder == 1, "GPS diagnostic distinguishes callbacks, age, quality and duplicates without accepting them")
check(health.inputAccuracy == 70 && health.inputAgeMs == 0, "raw input quality is distinguishable from the retained accepted fix")

// Geometry-derived turns for providers without maneuver types (Apple Maps).
let jn = NavCoordinate(latitude: 35.001, longitude: 139.0)
let south = NavCoordinate(latitude: 35.0008, longitude: 139.0)
func east(_ dLat: Double, _ dLon: Double) -> NavCoordinate { NavCoordinate(latitude: 35.001 + dLat, longitude: 139.0 + dLon) }
check(NavRouteService.geometricTurn(incoming: south, junction: jn, outgoing: east(0.0002, 0)) == 0, "straight on stays straight")
check(NavRouteService.geometricTurn(incoming: south, junction: jn, outgoing: east(0, 0.0003)) == 2, "geometry right turn")
check(NavRouteService.geometricTurn(incoming: south, junction: jn, outgoing: east(0, -0.0003)) == 1, "geometry left turn")
check(NavRouteService.geometricTurn(incoming: south, junction: jn, outgoing: east(0.0002, 0.0001)) == 4, "geometry slight right")
check(NavRouteService.geometricTurn(incoming: south, junction: jn, outgoing: east(-0.0002, 0.00008)) == 6, "geometry sharp right")
check(NavRouteService.geometricTurn(incoming: south, junction: jn, outgoing: east(-0.0002, 0.00001)) == 7, "geometry U-turn")
let walk = NavRouteService.point(along: [south, jn], meters: 11.1)!
check(abs(walk.latitude - 35.0009) < 0.000005, "point along a polyline")
check(NavRouteService.point(along: [south, jn], meters: 11.1, fromEnd: true)!.latitude < 35.001, "point along from the end")

let appleSteps: [([NavCoordinate], String, Double)] = [
    ([NavCoordinate(latitude: 35.0, longitude: 139.0)], "", 0),
    ([NavCoordinate(latitude: 35.0, longitude: 139.0), NavCoordinate(latitude: 35.001, longitude: 139.0)], "Head north", 111),
    ([NavCoordinate(latitude: 35.001, longitude: 139.0), NavCoordinate(latitude: 35.001, longitude: 139.001)], "Turn right onto B", 91),
    ([NavCoordinate(latitude: 35.001, longitude: 139.001), NavCoordinate(latitude: 35.002, longitude: 139.001)], "Turn left onto C", 111),
]
let appleRaw = NavRouteService.geometricSteps(appleSteps, meters: 313, seconds: 90)
check(appleRaw.map(\.turn) == [0, 2, 1, 9], "zero-length depart dropped; geometry turns and an arrival")
check(abs(appleRaw.map(\.seconds).reduce(0, +) - 90) < 0.01, "Apple travel time is shared out by distance")
let appleRoute = try NavRouteService.build(appleRaw, meters: 313, seconds: 90, source: .apple)
check(appleRoute.source == .apple && appleRoute.points.count == 4 && appleRoute.steps.last?.turn == 9, "Apple route builds like OSRM")
check(route.source == .openStreetMap, "OSRM routes are tagged OpenStreetMap")
var tAp = NavProgressTracker()
check(tAp.update(sample(35, 139, 0), route: appleRoute, now: now).turn == 2, "Apple route guides the first right turn")

// Fallback policy.
let ok = appleRoute
let viaPrimary = try await NavRouteService.withFallback({ ok }, { throw NavFailure.noRoute })
check(viaPrimary.source == .apple, "primary success skips fallback")
let viaFallback = try await NavRouteService.withFallback({ throw NavFailure.message("down") }, { ok })
check(viaFallback.points.count == 4, "service error uses fallback")
let afterNoRoad = try await NavRouteService.withFallback({ throw NavFailure.noSegment }, { ok })
check(afterNoRoad.points.count == 4, "no-road answer still tries fallback")
func failure(_ primary: NavFailure, _ second: NavFailure?) async -> NavFailure? {
    do { _ = try await NavRouteService.withFallback({ throw primary }, second.map { s in { throw s } }); return nil }
    catch { return error as? NavFailure }
}
if case .noSegment? = await failure(.noSegment, .message("x")) {} else { check(false, "OSM data answer kept over Apple service error") }
if case .noMotorwayFreeRoute? = await failure(.message("down"), .noMotorwayFreeRoute) {} else { check(false, "Apple data answer beats OSM service error") }
if case .message("down")? = await failure(.message("down"), .message("x")) {} else { check(false, "primary service error kept when both fail") }
if case .message("down")? = await failure(.message("down"), nil) {} else { check(false, "no fallback rethrows") }
do { _ = try await NavRouteService.withFallback({ throw CancellationError() }, { ok }); check(false, "cancel must not fall back") }
catch { check(error is CancellationError, "cancellation is not retried on Apple") }
print("Navigation: Apple fallback, geometry turns and fallback policy passed")
