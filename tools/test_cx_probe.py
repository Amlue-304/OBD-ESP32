"""Offline checks: never scan Bluetooth or connect to a vehicle."""
import asyncio
import contextlib
import io
import unittest
from types import SimpleNamespace
from unittest.mock import patch

import cx_probe as probe


class ProbeTests(unittest.TestCase):
    def test_ignition_advance_signed_range_and_ecu_separation(self):
        self.assertEqual(probe.decode("010E", "7E8 03 41 0E 00\r7E9 03 41 0E FF\r>"),
                         {"7E8": -64, "7E9": 63.5})
        self.assertEqual(probe.decode("010E", "7E8 03 41 0E 8A"), {"7E8": 5})
        self.assertEqual(probe.decode("010E", "7E8 04 41 0E 8A"), {})
        self.assertEqual(probe.decode("010E", "XYZ 03 41 0E 8A"), {})
        self.assertEqual(probe.decode("010E", "7E0 03 41 0E 8A"), {})

    def test_recorded_mini_support(self):
        page = probe.support_page("7E8 06 41 00 BE 3F A8 13\r7E9 06 41 00 98 18 80 01\r>", 0)
        self.assertTrue({0x0C, 0x0D, 0x0E, 0x20}.issubset(page["7E8"]))
        self.assertNotIn(0x0E, page["7E9"])
        self.assertEqual(probe.support_page("NO DATA\r>", 0), {})
        self.assertEqual(probe.support_page("18DAF110 06 41 00 BE 3F A8 13", 0), {})
        with self.assertRaises(RuntimeError):
            probe.support_page("7E8 06 41 00 BE 3F A8 13\r7E8 06 41 00 00 00 00 00", 0)

    def test_summary_does_not_mix_ecus_or_call_missing_data_zero(self):
        samples = [dict(command="0142", values={"7E8": 12.3, "7E9": 12.4}, elapsed_ms=90, offset_s=0),
                   dict(command="0142", values={}, elapsed_ms=110, offset_s=1),
                   dict(command="0142", values={"7E8": 12.5}, elapsed_ms=100, offset_s=2)]
        result = probe.source_summary(samples, 3)["by_command"]["0142"]
        self.assertEqual(result["without_decoded_reply"], 1)
        self.assertEqual(result["sources"]["7E8"]["minimum"], 12.3)
        self.assertEqual(result["sources"]["7E8"]["max_gap_s"], 2)
        self.assertEqual(result["sources"]["7E9"]["valid"], 1)

    def test_validation_is_paced_finite_and_only_polls_supported(self):
        clock = [0.0]
        sends = []
        records = []

        async def sleep(delay):
            clock[0] += delay

        class FakeUART:
            async def command(self, cmd):
                sends.append((clock[0], cmd))
                clock[0] += .09
                pid = cmd[2:]
                return f"7E8 03 41 {pid} 00\r>"

        with patch.object(probe, "time", SimpleNamespace(monotonic=lambda: clock[0])), \
             patch.object(probe.asyncio, "sleep", sleep), contextlib.redirect_stdout(io.StringIO()):
            asyncio.run(probe.validate(FakeUART(), records.append, {"7E8": {0x0D, 0x0E}}))
        self.assertTrue(all(cmd in {"010D", "010E"} for _, cmd in sends))
        self.assertTrue(all(b[0] - a[0] >= .1 - 1e-9 for a, b in zip(sends, sends[1:])))
        summaries = [r for r in records if r["event"] == "validation_summary"]
        self.assertEqual(len(summaries), 2)
        self.assertTrue(all(r["requests"] <= 600 and r["duration_s"] <= 60.1 for r in summaries))
        self.assertLess(clock[0], 121)

    def test_transport_error_aborts_without_retry(self):
        records = []
        class FailingUART:
            async def command(self, cmd):
                raise TimeoutError("simulated timeout")
        with contextlib.redirect_stdout(io.StringIO()), self.assertRaises(TimeoutError):
            asyncio.run(probe.validate(FailingUART(), records.append, {"7E8": {0x0D}}))
        self.assertEqual([r["event"] for r in records], ["validation_start", "validation_error"])

    def test_road_recording_segments_and_monotonic_timestamps(self):
        clock = [1000.0]
        records = []
        async def sleep(delay):
            clock[0] += delay
        class FakeUART:
            async def command(self, cmd):
                clock[0] += .09
                return "7E8 03 41 0D 20\r>"
        with patch.object(probe, "time", SimpleNamespace(monotonic=lambda: clock[0])), \
             patch.object(probe.asyncio, "sleep", sleep), contextlib.redirect_stdout(io.StringIO()):
            asyncio.run(probe.record_drive(FakeUART(), records.append, {"7E8": {0x0D}}, 125))
        starts = [r for r in records if r["event"] == "validation_start"]
        self.assertEqual([r["target_duration_s"] for r in starts], [60, 60, 5])
        samples = [r for r in records if r["event"] == "sample"]
        self.assertEqual({r["segment"] for r in samples}, {1, 2, 3})
        self.assertTrue(all(b["request_started_uptime_s"] - a["request_started_uptime_s"] >= .1 - 1e-9
                            for a, b in zip(samples, samples[1:])))
        self.assertTrue(all(r["response_received_uptime_s"] > r["request_started_uptime_s"] for r in samples))
        self.assertLessEqual(len(samples), 1250)

    def test_write_commands_rejected_before_bluetooth(self):
        for command in ("04", "1101", "2E123400", "ATSH7E0"):
            with self.assertRaises(ValueError):
                asyncio.run(probe.UART(None).command(command))


if __name__ == "__main__":
    unittest.main()
