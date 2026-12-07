#!/usr/bin/env python3
"""Plan or run a bounded, owner-authorized iPhone navigation notification test.

Default is read-only. --run changes the entire phone's simulated location.
After setting the start point, type START within 60 seconds to play the route.
Every attempted run executes `location clear` on completion or interruption.
"""
import argparse
import json
import math
from pathlib import Path
import select
import signal
import subprocess
import sys
import time
from urllib.parse import urlencode


def route_details(path):
    route = json.loads(Path(path).read_text())
    points = route["waypoints"]
    speed = route["speed"]
    if route.get("mode") != "interval" or route.get("interval") != 1.0:
        raise ValueError("Expected one-second interval mode")
    if not 2 <= len(points) <= 1000 or not math.isfinite(speed) or not 0 < speed <= 10:
        raise ValueError("Invalid points or speed")
    for point in points:
        lat, lon = point["latitude"], point["longitude"]
        if not math.isfinite(lat) or not math.isfinite(lon) or not -90 <= lat <= 90 or not -180 <= lon <= 180:
            raise ValueError("Invalid coordinate")
    distance = 0.0
    for a, b in zip(points, points[1:]):
        lat1, lat2 = map(math.radians, (a["latitude"], b["latitude"]))
        dl = math.radians(b["longitude"] - a["longitude"])
        h = math.sin((lat2 - lat1) / 2) ** 2 + math.cos(lat1) * math.cos(lat2) * math.sin(dl / 2) ** 2
        distance += 6371000 * 2 * math.asin(math.sqrt(min(1, h)))
    duration = math.ceil(distance / speed) + 5
    if not 0 < distance <= 1500 or duration > 150:
        raise ValueError("This probe accepts routes up to 1.5 km and 150 seconds only")
    return points, distance, duration


def command(device, operation, extra=(), timeout=20):
    args = ["xcrun", "devicectl", "device", "simulate", "location", operation,
            "--device", device, *extra]
    result = subprocess.run(args, capture_output=True, text=True, timeout=timeout)
    if result.returncode:
        raise RuntimeError(f"Location {operation} failed (exit {result.returncode})")


def wait_for_start():
    print("START POINT SET. Start the public route in Google Maps, lock the phone, then type START (60s limit).", flush=True)
    ready, _, _ = select.select([sys.stdin], [], [], 60)
    return bool(ready) and sys.stdin.readline().strip() == "START"


def run_probe(device, path, points, duration, run=command, wait=wait_for_start, clock=time.monotonic, sleep=time.sleep, settle=0):
    try:
        first = points[0]
        run(device, "coordinate", ["--latitude", str(first["latitude"]), "--longitude", str(first["longitude"])])
        if not wait():
            raise RuntimeError("No START received; test cancelled")
        if settle:
            print(f"WAITING {settle}s FOR NAVIGATION TO UPDATE AT START", flush=True)
            sleep(settle)
        begin = clock()
        print("PLAYING PUBLIC TEST ROUTE", flush=True)
        run(device, "route", ["--route-file", str(Path(path).resolve())], timeout=duration + 10)
        # Some CoreDevice versions return as soon as the scenario is scheduled.
        while clock() - begin < duration:
            sleep(max(0, min(1, duration - (clock() - begin))))
    finally:
        print("RESTORING ACTUAL LOCATION", flush=True)
        try:
            run(device, "clear")
        except (RuntimeError, subprocess.TimeoutExpired, OSError):
            print("RESTORE FAILED: reconnect the phone and run location clear before resuming normal use.", file=sys.stderr, flush=True)
            raise
        print("LOCATION CLEAR SUCCEEDED", flush=True)


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--route", required=True)
    parser.add_argument("--device")
    parser.add_argument("--run", action="store_true", help="Change the connected phone's system location")
    parser.add_argument("--start-immediately", action="store_true", help="For an already running navigation; settle 10s at start, then move")
    args = parser.parse_args()
    points, distance, duration = route_details(args.route)
    origin, destination = points[0], points[-1]
    url = "https://www.google.com/maps/dir/?" + urlencode({
        "api": 1, "origin": f'{origin["latitude"]},{origin["longitude"]}',
        "destination": f'{destination["latitude"]},{destination["longitude"]}', "travelmode": "driving"})
    print(f"Public sample: {distance:.0f}m, {len(points)} waypoints, at most {duration}s playback; no user location queried.")
    print(url)
    if not args.run:
        print("DRY RUN: no device commands executed")
        return
    if not args.device:
        parser.error("--run requires an explicit --device")
    def interrupted(signum, frame):
        raise KeyboardInterrupt
    signal.signal(signal.SIGTERM, interrupted)
    if args.start_immediately:
        run_probe(args.device, args.route, points, duration, wait=lambda: True, settle=10)
    else:
        run_probe(args.device, args.route, points, duration)


if __name__ == "__main__":
    main()
