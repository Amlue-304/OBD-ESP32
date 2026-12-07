#!/usr/bin/env python3
"""Fixed, read-only OBDLink CX snapshot. No arbitrary ECU commands."""
import argparse
import asyncio
import json
import math
import statistics
import time
from datetime import datetime, timezone
from pathlib import Path

SERVICE = "0000fff0-0000-1000-8000-00805f9b34fb"
NOTIFY = "0000fff1-0000-1000-8000-00805f9b34fb"
WRITE = "0000fff2-0000-1000-8000-00805f9b34fb"
MAX_RESPONSE_BYTES = 65_536
# AT commands configure/read the adapter, not vehicle coding.
SETUP = ("ATI", "ATE0", "ATL0", "ATS1", "ATH1", "ATSP0")
QUERIES = (
    ("ATDPN", "Adapter selected protocol (before auto detection)"),
    ("ATRV", "Adapter supply voltage"),
    ("0100", "Supported PIDs 01-20"),
    ("ATDPN", "Adapter selected protocol (after auto detection)"),
    ("0120", "Supported PIDs 21-40"),
    ("0140", "Supported PIDs 41-60"),
    ("010C", "Engine RPM"),
    ("010D", "Vehicle speed"),
    ("0105", "Coolant temperature"),
    ("015C", "Engine oil temperature"),
    ("010F", "Intake air temperature"),
    ("010B", "Intake manifold absolute pressure"),
    ("0133", "Barometric pressure"),
    ("0142", "Control module voltage"),
    ("0104", "Calculated engine load"),
    ("0110", "Mass air flow rate"),
    ("0111", "Absolute throttle position"),
    ("012F", "Fuel tank level input"),
    ("0146", "Ambient air temperature"),
    ("0149", "Accelerator pedal position D"),
    ("010E", "Ignition timing advance"),
)
ALLOWED = set(SETUP) | {cmd for cmd, _ in QUERIES}
CORE = ("010C", "0142", "0105", "015C", "010F", "010B")
WEIGHTED = (
    "010C", "010B", "010C", "010B", "0142",
    "010C", "010B", "0105", "010C", "010B",
    "015C", "010C", "010B", "0142", "010C",
    "010F", "010B", "010C", "010D", "010C",
)


def decode(cmd, raw):
    """Decode only short, header-enabled Mode 01 replies; keep ECU sources."""
    sizes = {"0C": 2, "0D": 1, "05": 1, "5C": 1, "0F": 1,
             "0B": 1, "33": 1, "42": 2, "04": 1, "10": 2,
             "11": 1, "2F": 1, "46": 1, "49": 1, "0E": 1}
    if not cmd.startswith("01") or cmd[2:] not in sizes:
        return {}
    pid = cmd[2:]
    values = {}
    for line in raw.splitlines():
        fields = line.split()
        if len(fields) != 4 + sizes[pid] or fields[2:4] != ["41", pid]:
            continue
        try:
            if (len(fields[0]) != 3 or not 0x7E8 <= int(fields[0], 16) <= 0x7EF
                    or int(fields[1], 16) != 2 + sizes[pid]):
                continue
            data = [int(v, 16) for v in fields[4:]]
            if any(v < 0 or v > 255 for v in data):
                continue
            a = data[0]
            if pid == "0C":
                value = (256 * a + data[1]) / 4
            elif pid == "42":
                value = (256 * a + data[1]) / 1000
            elif pid == "10":
                value = (256 * a + data[1]) / 100
            elif pid == "0E":
                value = a / 2 - 64
            elif pid in ("05", "5C", "0F", "46"):
                value = a - 40
            elif pid in ("04", "11", "2F", "49"):
                value = a * 100 / 255
            else:
                value = a
            values[fields[0]] = value
        except ValueError:
            continue
    return values


def support_page(raw, base):
    """This Mac probe handles the owner's 11-bit CAN only, not the app's router."""
    result = {}
    for line in raw.upper().splitlines():
        fields = line.split()
        if len(fields) != 8 or fields[1:4] != ["06", "41", f"{base:02X}"]:
            continue
        try:
            if len(fields[0]) != 3 or not 0x7E8 <= int(fields[0], 16) <= 0x7EF:
                continue
            if any(len(b) != 2 or not 0 <= int(b, 16) <= 255 for b in fields[4:]):
                continue
            bits = int("".join(fields[4:]), 16)
            pids = {base + i + 1 for i in range(32) if bits & (1 << (31 - i))}
            if fields[0] in result and result[fields[0]] != pids:
                raise RuntimeError("Conflicting support replies from one ECU")
            result[fields[0]] = pids
        except ValueError:
            continue
    return result


# Same target intervals/order as Telemetry.swift; actual iPhone cadence must be
# measured separately. The physical protocol parser remains in the iOS router.
VALIDATION_ORDER = ("010D", "010C", "0105", "015C", "0142", "010F", "010B",
                    "0133", "012F", "0146", "0104", "0110", "0111", "0149", "010E")
VALIDATION_INTERVALS = {
    "retro": {"010D": .25, "010C": .25, "0111": 1, "0105": 4, "015C": 4,
              "0142": 10, "010B": 10, "010F": 15},
    "engine": dict(zip(VALIDATION_ORDER, (5, .2, 2, 2, 5, 3, 1, 10, 15, 15, 3, 3, 3, 3, 2))),
    # Balanced road recording, distinct from the app's per-screen schedules.
    "drive": dict(zip(VALIDATION_ORDER, (.5, .5, 5, 5, 5, 5, 1, 10, 20, 20, 2, 2, 1, 2, 1))),
}


def source_summary(samples, elapsed):
    result = {"duration_s": elapsed, "requests": len(samples), "by_command": {}}
    for cmd in sorted({s["command"] for s in samples}):
        attempted = [s for s in samples if s["command"] == cmd]
        sources = sorted({source for s in attempted for source in s["values"]})
        per_source = {}
        for source in sources:
            valid = [s for s in attempted if source in s["values"]]
            values = [s["values"][source] for s in valid]
            gaps = [b["offset_s"] - a["offset_s"] for a, b in zip(valid, valid[1:])]
            latencies = sorted(s["elapsed_ms"] for s in valid)
            per_source[source] = {
                "valid": len(valid), "replies_per_s": len(valid) / elapsed,
                "first": values[0], "last": values[-1], "minimum": min(values), "maximum": max(values),
                "median_latency_ms": statistics.median(latencies),
                "p95_latency_ms": latencies[math.ceil(len(latencies) * .95) - 1],
                "max_gap_s": max(gaps) if gaps else None,
            }
        result["by_command"][cmd] = {"attempts": len(attempted),
                                    "without_decoded_reply": sum(not s["values"] for s in attempted),
                                    "sources": per_source}
    return result


async def validate(uart, record, supported):
    """Two finite profiles; <=10 request starts/s, <=600 requests per profile."""
    await collect_profiles(uart, record, supported, [("retro", 60), ("engine", 60)])


async def record_drive(uart, record, supported, seconds):
    # Flush each response immediately and retain at most one minute in memory.
    profiles = [("drive", min(60, seconds - start)) for start in range(0, seconds, 60)]
    await collect_profiles(uart, record, supported, profiles)


async def collect_profiles(uart, record, supported, profiles):
    available = {cmd for cmd in VALIDATION_ORDER
                 if any(int(cmd[2:], 16) in pids for pids in supported.values())}
    if not available:
        raise RuntimeError("No supported catalog parameters; validation stopped")
    for segment, (profile, duration) in enumerate(profiles, 1):
        order = list(VALIDATION_ORDER)
        if profile == "engine":
            order.remove("010C"); order.insert(0, "010C")
        order = [cmd for cmd in order if cmd in available]
        intervals = VALIDATION_INTERVALS[profile]
        start = time.monotonic()
        deadline = start + duration
        last_request = start
        last_sent = {}
        samples = []
        record({"event": "validation_start", "profile": profile, "segment": segment,
                "target_duration_s": duration, "target_intervals_s": intervals,
                "request_start_limit_hz": 10})
        print(f"Sampling {profile} segment {segment}: {duration}s, maximum 10 requests/s...", flush=True)
        while len(samples) < 600:
            cmd = min(order, key=lambda c: last_sent[c] + intervals.get(c, 30) if c in last_sent else start)
            due = last_sent[cmd] + intervals.get(cmd, 30) if cmd in last_sent else start
            send_at = max(due, last_request + .1)
            if send_at >= deadline:
                break
            await asyncio.sleep(max(0, send_at - time.monotonic()))
            if time.monotonic() >= deadline:
                break
            before = time.monotonic()
            last_sent[cmd] = last_request = before
            try:
                raw = await asyncio.wait_for(uart.command(cmd), timeout=5)
            except Exception as exc:
                record({"event": "validation_error", "profile": profile, "segment": segment,
                        "command": cmd, "error": repr(exc)})
                raise  # Do not reuse a timed-out response stream or silently retry.
            after = time.monotonic()
            sample = {"event": "sample", "profile": profile, "segment": segment,
                      "command": cmd, "raw": raw, "request_started_uptime_s": before,
                      "response_received_uptime_s": after,
                      "values": decode(cmd, raw), "elapsed_ms": (after - before) * 1000,
                      "offset_s": after - start}
            samples.append(sample)
            record(sample)
        summary = {"event": "validation_summary", "profile": profile, "segment": segment,
                   **source_summary(samples, time.monotonic() - start)}
        record(summary)
        print(json.dumps({"profile": profile, "segment": segment, "requests": len(samples),
                          "duration_s": summary["duration_s"],
                          "without_decoded_reply": sum(not s["values"] for s in samples)},
                         ensure_ascii=False), flush=True)


def summarize(samples, elapsed):
    result = {"duration_s": elapsed, "requests": len(samples),
              "requests_per_s": len(samples) / elapsed, "pids": {}}
    latencies = sorted(s["elapsed_ms"] for s in samples)
    if latencies:
        result["request_latency_ms"] = {
            "median": statistics.median(latencies),
            "p95": latencies[max(0, math.ceil(len(latencies) * .95) - 1)],
        }
    for cmd in sorted({s["command"] for s in samples}):
        attempted = [s for s in samples if s["command"] == cmd]
        valid = [s for s in attempted if "7E8" in s["values"]]
        values = [s["values"]["7E8"] for s in valid]
        gaps = [b["offset_s"] - a["offset_s"] for a, b in zip(valid, valid[1:])]
        item = {"attempts": len(attempted), "valid_7E8": len(valid),
                "samples_per_s": len(valid) / elapsed}
        if values:
            item.update(first=values[0], last=values[-1], minimum=min(values),
                        maximum=max(values), mean=statistics.mean(values))
        if gaps:
            item["median_interval_s"] = statistics.median(gaps)
            item["max_interval_s"] = max(gaps)
        result["pids"][cmd] = item
    return result


async def benchmark(uart, record):
    # No pacing delay: measure actual serialized request/response throughput.
    profiles = (("rpm_only", 12, ("010C",)),
                ("six_pids_equal", 24, CORE),
                ("weighted_display", 24, WEIGHTED))
    for name, duration, commands in profiles:
        print(f"Benchmark {name}: {duration}s...", flush=True)
        record({"event": "benchmark_start", "profile": name, "target_duration_s": duration})
        start = time.monotonic()
        samples = []
        index = 0
        while time.monotonic() - start < duration:
            cmd = commands[index % len(commands)]
            before = time.monotonic()
            try:
                raw = await uart.command(cmd)
            except Exception as exc:
                record({"event": "benchmark_error", "profile": name,
                        "command": cmd, "error": repr(exc)})
                raise
            after = time.monotonic()
            sample = {"event": "sample", "profile": name, "command": cmd,
                      "raw": raw, "values": decode(cmd, raw),
                      "elapsed_ms": (after - before) * 1000,
                      "offset_s": after - start}
            samples.append(sample)
            record(sample)
            index += 1
        summary = summarize(samples, time.monotonic() - start)
        record({"event": "benchmark_summary", "profile": name, **summary})
        print(json.dumps({"profile": name, **summary}, ensure_ascii=False), flush=True)


class UART:
    def __init__(self, client):
        self.client = client
        self.pending = None
        self.buffer = bytearray()

    def receive(self, _characteristic, data):
        if self.pending is None or self.pending.done():
            return
        if len(data) > MAX_RESPONSE_BYTES - len(self.buffer):
            self.pending.set_exception(RuntimeError("Adapter response exceeded 64 KiB"))
            return
        self.buffer.extend(data)
        if b">" in self.buffer:
            self.pending.set_result(bytes(self.buffer).decode("ascii", errors="replace"))

    async def command(self, cmd):
        if cmd not in ALLOWED:
            raise ValueError("Command not allowed")
        self.buffer.clear()
        self.pending = asyncio.get_running_loop().create_future()
        try:
            # All fixed commands are under the default 20-byte payload limit.
            await asyncio.wait_for(
                self.client.write_gatt_char(WRITE, (cmd + "\r").encode("ascii"), response=True),
                timeout=90,
            )
            return await asyncio.wait_for(self.pending, timeout=30)
        finally:
            self.pending = None


async def run(args):
    paced = args.validate or args.record_seconds is not None
    try:
        from bleak import BleakClient, BleakScanner
    except ImportError:
        raise SystemExit("Install dependency: .venv/bin/python -m pip install 'bleak>=0.22,<1'")

    found = await BleakScanner.discover(timeout=10, return_adv=True)
    candidates = []
    for device, adv in found.values():
        name = adv.local_name or device.name or ""
        services = [s.lower() for s in adv.service_uuids]
        if "obdlink" in name.lower() or SERVICE in services:
            candidates.append(device)
            print(f"{device.address}  {name}", flush=True)
    if args.scan:
        if not candidates:
            print("No OBDLink candidate found. Close phone apps, check power/range and Bluetooth permission.")
        return
    matches = [device for device in candidates if device.address.lower() == args.device.lower()]
    if len(matches) != 1:
        raise SystemExit("Selected device not discovered as an OBDLink candidate. Run --scan again.")

    output = Path(args.output)
    output.mkdir(parents=True, exist_ok=True)
    path = output / (datetime.now().strftime("cx-%Y%m%d-%H%M%S-%f") + ".jsonl")
    print(f"Raw log: {path.resolve()}", flush=True)
    with path.open("x", encoding="utf-8") as log:
        written_bytes = 0
        def record(item):
            nonlocal written_bytes
            item["time_utc"] = datetime.now(timezone.utc).isoformat()
            line = json.dumps(item, ensure_ascii=False) + "\n"
            size = len(line.encode("utf-8"))
            if written_bytes + size > 8 * 1024 * 1024:
                raise RuntimeError("Probe log reached 8 MiB; stopped without creating another file")
            log.write(line)
            written_bytes += size
            log.flush()

        record({"event": "start", "device": matches[0].address,
                "mode": "drive" if args.record_seconds is not None else ("validate" if args.validate else "snapshot"),
                "requested_recording_s": args.record_seconds})
        try:
            print("Connecting BLE; allow any macOS pairing prompt...", flush=True)
            async with BleakClient(matches[0], timeout=60) as client:
                record({"event": "ble_connected"})
                print("BLE connected; enabling encrypted notifications...", flush=True)
                # Authentication is triggered by subscribing on macOS.
                uart = UART(client)
                await asyncio.wait_for(client.start_notify(NOTIFY, uart.receive), timeout=90)
                record({"event": "notifications_enabled"})
                print("Notifications enabled; reading adapter and vehicle...", flush=True)
                supported = {}
                protocol_confirmed = False
                snapshot_last_request = time.monotonic()
                for cmd, label in [(c, "Adapter setup") for c in SETUP] + list(QUERIES):
                    if paced and cmd.startswith("01") and cmd != "0100":
                        pid = int(cmd[2:], 16)
                        if not any(pid in pids for pids in supported.values()):
                            record({"event": "skipped_unsupported", "command": cmd})
                            continue
                    if paced:
                        await asyncio.sleep(max(0, snapshot_last_request + .1 - time.monotonic()))
                        snapshot_last_request = time.monotonic()
                    try:
                        raw = await uart.command(cmd)
                    except Exception as exc:
                        record({"command": cmd, "error": repr(exc)})
                        raise
                    record({"command": cmd, "label": label, "raw": raw,
                            "values": decode(cmd, raw)})
                    print(f"{cmd} [{label}]: {raw.strip().replace(chr(13), ' | ')}", flush=True)
                    if cmd in SETUP and any(marker in raw.upper() for marker in ("?", "ERROR", "UNABLE")):
                        raise RuntimeError(f"Adapter setup failed: {cmd}")
                    if paced and cmd in ("0100", "0120", "0140"):
                        base = int(cmd[2:], 16)
                        page = support_page(raw, base)
                        if base == 0 and not page:
                            raise RuntimeError("Validation needs valid 11-bit CAN support replies")
                        for source, pids in page.items():
                            if base == 0 or base in supported.get(source, set()):
                                supported.setdefault(source, set()).update(pids)
                    if paced and cmd == "ATDPN" and supported:
                        reported = {line.strip().removeprefix("A") for line in raw.upper().replace(">", "").splitlines()}
                        detected = reported & set("0123456789")
                        if len(detected) != 1 or not detected.issubset({"6", "8"}):
                            raise RuntimeError("Mac validation supports 11-bit CAN only; use the iPhone router for other protocols")
                        protocol_confirmed = True
                if args.benchmark:
                    await benchmark(uart, record)
                if paced:
                    if not protocol_confirmed:
                        raise RuntimeError("Protocol was not confirmed after auto detection")
                    if args.record_seconds is not None:
                        await record_drive(uart, record, supported, args.record_seconds)
                    else:
                        await validate(uart, record, supported)
                await client.stop_notify(NOTIFY)
        except asyncio.CancelledError:
            record({"event": "stopped", "reason": "cancelled or overall time limit"})
            raise
        except Exception as exc:
            record({"event": "aborted", "error": repr(exc)})
            raise
        record({"event": "complete"})


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    mode = parser.add_mutually_exclusive_group(required=True)
    mode.add_argument("--scan", action="store_true", help="Scan only; no connection")
    mode.add_argument("--device", help="Exact identifier printed by --scan")
    parser.add_argument("--output", default="logs")
    sampling = parser.add_mutually_exclusive_group()
    sampling.add_argument("--benchmark", action="store_true", help="Legacy 60s unpaced throughput measurement")
    sampling.add_argument("--validate", action="store_true", help="120s paced engine sampling, supported PIDs only, 11-bit CAN")
    sampling.add_argument("--record-seconds", type=int, help="60-1800s paced road recording, one-minute summaries, 11-bit CAN")
    args = parser.parse_args()
    if args.record_seconds is not None and not 60 <= args.record_seconds <= 1800:
        parser.error("--record-seconds must be 60 through 1800")
    if args.scan and (args.benchmark or args.validate or args.record_seconds is not None):
        parser.error("Sampling requires --device")
    try:
        async def bounded_run():
            if args.record_seconds is not None:
                await asyncio.wait_for(run(args), timeout=args.record_seconds + 360)
            elif args.validate:
                await asyncio.wait_for(run(args), timeout=480)
            else:
                await run(args)
        asyncio.run(bounded_run())
    except KeyboardInterrupt:
        raise SystemExit("Stopped.")
    except Exception as exc:
        raise SystemExit(f"Probe stopped: {exc!r}. If a log path was printed, that log is retained. No automatic retry.")


if __name__ == "__main__":
    main()
