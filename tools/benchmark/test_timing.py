import unittest

from timing import describe, summarize


def sample(seq=1, run=1, warmup=0, length=1000, count=60, packets=True):
    return (f"ML_SAMPLE_V1 run={run} mode=3 seq={seq} elapsed_ms=2000 warmup={warmup} skipped=0\n"
            f"ML_TIMING_V1 duration_ms={length} accepted={count} bytes=1000000 jitter_n=59 "
            "jitter_sum_us=59000 over33=3 over50=2 over100=1 events=3\n"
            "ML_FRAME_V1 peak=1 frame=99 gap_us=112396 arrival_us=110000 assembly_us=890 "
            "queue_us=42 prepare_us=23 feed_us=183 host_01ms=25\n"
            "ML_FRAME_V1 peak=0 frame=98 gap_us=51999 arrival_us=52000 assembly_us=390 "
            "queue_us=42 prepare_us=11 feed_us=183 host_01ms=25\n"
            "ML_FRAME_V1 peak=0 frame=96 gap_us=37123 arrival_us=36000 assembly_us=290 "
            "queue_us=42 prepare_us=10 feed_us=183 host_01ms=25\n"
            + ("ML_PACKET_V1 packets=1200 holes=0 late_or_repeat=1 silence_us=110000 repaired=0 "
               "block_to_repair_us=0\n" if packets else ""))


class TimingTests(unittest.TestCase):
    def test_unequal_windows_and_warmup(self):
        data = (sample(warmup=1) + sample(2) + sample(3, length=1500, count=82) + sample(run=2))
        r = summarize(data.splitlines(), 1)
        self.assertEqual(r["first"], 2)
        self.assertEqual(r["fps"], 56.8)
        self.assertEqual(r["mbps"], 6.4)
        self.assertEqual(r["jitter_ms"], 1)
        self.assertEqual((r["over33"], r["over50"], r["over100"]), (6, 4, 2))
        self.assertIn("112.396 ms", describe(r))
        self.assertEqual(summarize(data.splitlines())["run"], 2)

    def test_missing_rx(self):
        text = describe(summarize(sample(packets=False).splitlines()))
        self.assertNotIn("packet silence", text)
        self.assertIn("feed 0.183 ms", text)

    def test_unusable_records(self):
        for data in ("", sample(warmup=1), sample(length=0), sample()+sample(),
                     sample().replace("over50=2", "over50=2 over50=2"),
                     sample().replace("over100=1", "over100=3")):
            with self.assertRaises(ValueError):
                summarize(data.splitlines())

    def test_no_pair(self):
        data = ["ML_SAMPLE_V1 run=2 mode=0 seq=7 elapsed_ms=7001 warmup=0 skipped=1",
                "ML_TIMING_V1 duration_ms=1000 accepted=1 bytes=600 jitter_n=0 "
                "jitter_sum_us=0 over33=0 over50=0 over100=0 events=0"]
        self.assertIn("No accepted frame pair", describe(summarize(data)))
