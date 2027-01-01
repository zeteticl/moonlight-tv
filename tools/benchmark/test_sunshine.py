import unittest
import tempfile
from pathlib import Path

from sunshine import correlate, events, fec_hint, latency_summaries, packetization_us_v2025
from nvenc import Session, matching


def row(count=5, alerts=2, silence=False):
    lines = []
    for n in range(count):
        lines.append(f"ML_SAMPLE_V1 run=1 mode=3 seq={n+1} elapsed_ms={1000*n} warmup=0 skipped=0")
        lines.append(f"ML_FEC_V1 holes=2 late=0 repaired=0 missing=2 outage={int(silence)} candidate={int(n < alerts)}")
    return lines


class SunshineTests(unittest.TestCase):
    def test_minimum_windows_and_no_outages(self):
        for lines, pct in ((row(), 25), (row(4), 20), (row(6, 1), 20), (row(6, 3, True), 20), ([], 20)):
            self.assertEqual(fec_hint(lines)["trial_fec_percent"], pct)

    def test_discontinuous_and_warm_samples(self):
        data = row(7)
        data[0] = data[0].replace("warmup=0", "warmup=1")
        self.assertEqual(fec_hint(data)["trial_fec_percent"], 20)
        self.assertEqual(fec_hint(row(7, 4)[0:4] + row(7, 4)[6:])["trial_fec_percent"], 20)
        self.assertRaises(ValueError, fec_hint, row() + [row()[-1]])

    def test_midnight_and_submilliseconds(self):
        out = list(events(["unrelated data", "23:59:59.997500 Verbose: Frame [80] :: send [16] shards...",
                           "00:00:00.007 Verbose: Key Frame [81] :: send [24] shards..."]))
        self.assertEqual(out, [(80, 0, 0, 16), (81, 9500, 1, 24)])

    def test_frame_matching_preserves_missing_data(self):
        lines = row(1) + ["ML_INGRESS_V1 peak_step=3 peak_media_us=50555",
                          "ML_FRAME_V1 peak=1 frame=10 gap_us=950000 arrival_us=948000"]
        host = [(7, 0, 0, 1), (8, 17000, 0, 2), (8, 18000, 0, 4),
                (9, 33100, 0, 2), (10, 50000, 1, 4)]
        out = correlate(host, lines)
        self.assertEqual(out["host_frames"], 4)
        self.assertEqual(out["peaks"][0]["host_span_us"], 50000)
        self.assertEqual(out["peaks"][0]["host_max_gap_us"], 18000)
        self.assertEqual(out["peaks"][0]["host_keyframes"], 1)
        self.assertIsNone(correlate(host[1:], lines)["peaks"][0]["host_max_gap_us"])
        self.assertRaises(ValueError, correlate, host[::-1], lines)
        self.assertRaises(ValueError, correlate, [], lines)
        self.assertRaises(ValueError, correlate, host, lines + ["ML_SAMPLE_V1 run=2"])

    def test_version_specific_clock(self):
        self.assertIsNone(packetization_us_v2025(0))
        self.assertEqual(packetization_us_v2025(1000000), 990000)
        self.assertEqual(packetization_us_v2025(16667), 16500)
        self.assertEqual(packetization_us_v2025(78233), 77451)

    def test_encoder_session_scope(self):
        rows = [Session(0, 10, 0, 1, 1920, 1080, 60, 2050),
                Session(0, 20, 0, 1, 1920, 1080, 30, 1500)]
        self.assertEqual(matching(rows, 10), [(1920, 1080, 60, 2050)])
        self.assertEqual(matching(rows, 11), [])

    def test_summaries_return_no_raw_data(self):
        with tempfile.TemporaryDirectory() as folder:
            log = Path(folder) / "host.log"
            log.write_text("private\n"
                           "Frame processing latency (min/max/avg): 2.3ms/5.3ms/2.45ms\n"
                           "Frame processing latency (min/max/avg): 1.5ms/2.2ms/1.80ms\n"
                           "Frame processing latency (min/max/avg): 2.4ms/0.9ms/0.5ms\n")
            self.assertEqual(latency_summaries(log), {
                "Frame processing latency": {"max_ms": 5.3, "intervals": 2}
            })

    def test_host_clock_regression(self):
        self.assertRaises(ValueError, correlate, [(1, 1, 1, 5), (2, 0, 0, 1)], row())


if __name__ == "__main__":
    unittest.main()
