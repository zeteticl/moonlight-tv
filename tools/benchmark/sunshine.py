"""Read Sunshine frame-send events and Moonlight Lab samples, locally.

Only numeric summaries are printed. Never share raw verbose host logs.
The asynchronous logger can timestamp a message after a send. Treat the
log as supporting evidence. Never subtract clocks on different devices.
"""
import argparse
import json
import re
from pathlib import Path

STAMP = re.compile(r"(\d\d):(\d\d):(\d\d)(?:[.,](\d{1,9}))?")
SEND = re.compile(r"\b(Key )?Frame\s*\[(\d+)\]\s*::\s*send\s*\[(\d+)\]\s*shards", re.I)
LEVELS = ("Frame processing latency", "Network: each send_batch() latency",
          "Network: frame's overall network latency", "Network: each FEC block latency")


def packetization_us_v2025(media_us):
    """Sunshine v2025.122.141614 uses integer 1000/90 = 11 us per tick.

    Undo the TV's nominal 90 kHz conversion first. Never apply this to
    unknown host versions. This measures packet preparation, not egress.
    """
    return (media_us * 9 + 50) // 100 * 11 if media_us else None


def events(lines):
    """Read one connection. Yield (frame number, relative microseconds, key, shard count)."""
    zero = last = None
    day = 0
    for line in lines:
        match = SEND.search(line)
        if not match:
            continue
        clock = STAMP.search(line, 0, match.start())
        if not clock:
            continue
        hh, mm, ss = map(int, clock.groups()[:3])
        if hh >= 24 or mm >= 60 or ss >= 60:
            continue
        now = (hh * 3600 + mm * 60 + ss) * 1_000_000 + int(((clock[4] or "") + "000000")[:6])
        if last is not None and now < last - 43_200_000_000:
            day += 86_400_000_000
        last = now
        if zero is None:
            zero = now
        yield int(match[2]), day + now - zero, int(bool(match[1])), int(match[3])


def fec_hint(lines):
    """Return the next trial's temporary Sunshine setting, assuming a 20% baseline."""
    valid = pressure = outages = skipped = 0
    warm = True
    runs = set()
    last_seq = None
    seen = False
    for line in lines:
        if not line.startswith(("ML_SAMPLE_V1 ", "ML_FEC_V1 ")):
            continue
        row = dict(re.findall(r"\b([a-z_]+)=(\d+)\b", line))
        if line.startswith("ML_SAMPLE"):
            seq = int(row["seq"])
            runs.add(int(row["run"]))
            if last_seq is not None and seq != last_seq + 1:
                skipped += 1
            last_seq = seq
            skipped += int(row["skipped"])
            warm = int(row["warmup"]) != 0
            seen = False
        elif not warm:
            if seen:
                raise ValueError("Duplicate FEC record")
            seen = True
            valid += 1
            pressure += int(row["candidate"]) == 1
            outages += int(row["outage"]) == 1
    if len(runs) > 1:
        raise ValueError("Select one connection for FEC advice")
    try_more = valid >= 5 and not skipped and not outages and pressure >= 2
    return dict(windows=valid, pressure=pressure, outages=outages, trial_fec_percent=25 if try_more else 20)


def correlate(rows, lines):
    # Aggregate multiple FEC blocks by frame, retaining the last send per frame.
    frames = {}
    for index, ts, key, shards in rows:
        if frames and (index < previous or ts < time_us):
            raise ValueError("Select a single stream with a continuous host clock")
        previous, time_us = index, ts
        frames[index] = (ts, key, shards + frames.get(index, (0, 0, 0))[2])
    if len(frames) < 2:
        raise ValueError("Need verbose Sunshine frame-send records for this stream")
    peaks = []
    span = None
    runs = set()
    for line in lines:
        if line.startswith("ML_SAMPLE_V1 "):
            sample = dict(re.findall(r"(\w+)=(\d+)", line))
            runs.add(int(sample["run"]))
            span = None
        elif line.startswith("ML_INGRESS_V1 "):
            span = dict(re.findall(r"(\w+)=(\d+)", line))
        elif line.startswith("ML_FRAME_V1 peak=1 ") and span is not None:
            point = dict(re.findall(r"(\w+)=(\d+)", line))
            end = int(point["frame"])
            step = int(span["peak_step"])
            if not step or step > 32767 or int(point["gap_us"]) <= 50000:
                continue
            item = dict(frame=end, step=step, gap_us=int(point["gap_us"]),
                        arrival_us=int(point["arrival_us"]), media_us=int(span["peak_media_us"]),
                        host_span_us=None, host_max_gap_us=None, host_keyframes=None)
            if all(i in frames for i in range(end - step, end + 1)):
                item.update(host_span_us=frames[end][0] - frames[end-step][0],
                            host_max_gap_us=max(frames[i][0]-frames[i-1][0] for i in range(end-step+1, end+1)),
                            host_keyframes=sum(frames[i][1] for i in range(end-step+1, end+1)))
            peaks.append(item)
    if len(runs) != 1:
        raise ValueError("Select one TV connection")
    return dict(host_frames=len(frames), peaks=peaks)


def latency_summaries(path):
    """Summarize host counters measured by Sunshine independently of log delivery."""
    totals = {}
    patterns = [(level, re.compile(re.escape(level) + r" \(min/max/avg\):\s*(\d+(?:\.\d+)?)ms/(\d+(?:\.\d+)?)ms/(\d+(?:\.\d+)?)ms"))
                for level in LEVELS]
    with path.open(encoding="utf-8", errors="replace") as log:
        for line in log:
            for name, pattern in patterns:
                m = pattern.search(line)
                if m:
                    minimum, maximum, mean = map(float, m.groups())
                    if minimum <= maximum and mean <= maximum + 0.01:
                        entry = totals.setdefault(name, dict(max_ms=0, intervals=0))
                        entry["intervals"] += 1
                        entry["max_ms"] = max(entry["max_ms"], maximum)
    return totals


def main():
    parser = argparse.ArgumentParser(description="Compare one TV stream with its matching Sunshine verbose log.")
    parser.add_argument("tv", type=Path)
    parser.add_argument("--sunshine", type=Path, help="Same test, one connection only. Keep this file private.")
    parser.add_argument("--sunshine-2025-122", action="store_true",
                        help="Also estimate packetization intervals for v2025.122.141614 only")
    args = parser.parse_args()
    lines = args.tv.read_text(encoding="utf-8").splitlines()
    result = fec_hint(lines)
    if args.sunshine_2025_122 and not args.sunshine:
        parser.error("--sunshine-2025-122 requires --sunshine")
    if args.sunshine:
        with args.sunshine.open(encoding="utf-8", errors="replace") as log:
            result.update(correlate(events(log), lines))
        result["clock_note"] = "Host log times are asynchronous. Check RTP and TV kernel intervals independently."
        if args.sunshine_2025_122:
            for row in result["peaks"]:
                row["packetization_us"] = packetization_us_v2025(row["media_us"])
        result["latencies"] = latency_summaries(args.sunshine)
    print(json.dumps(result, indent=2))


if __name__ == "__main__":
    main()
