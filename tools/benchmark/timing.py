"""Summarize the retained samples in a Moonlight Lab timing log, without any network access."""
import argparse
import re
from pathlib import Path

FIELDS = {
    "ML_SAMPLE_V1": "run mode seq elapsed_ms warmup skipped",
    "ML_TIMING_V1": "duration_ms accepted bytes jitter_n jitter_sum_us over33 over50 over100 events",
    "ML_FRAME_V1": "peak frame gap_us arrival_us assembly_us queue_us prepare_us feed_us host_01ms",
    "ML_INGRESS_V1": ("packets app_gap_us stamps kernel_gap_us read_lag_us "
                      "drop_counter drops peak_step peak_media_us"),
    "ML_PACKET_V1": "packets holes late_or_repeat silence_us repaired block_to_repair_us",
}


def read_samples(lines):
    """Only accept complete numeric records. Ignore unrelated lines, including host names."""
    sample = None
    for index, line in enumerate(lines, 1):
        words = line.split()
        if not words or words[0] not in FIELDS:
            continue
        key = words[0]
        fields = FIELDS[key].split()
        values = {}
        for token in words[1:]:
            name, _, value = token.partition("=")
            if name not in fields or name in values or not re.fullmatch("[0-9]{1,20}", value):
                raise ValueError(f"Invalid {key} field on line {index}")
            values[name] = int(value)
        if len(values) != len(fields):
            raise ValueError(f"Incomplete {key} on line {index}")
        if key == "ML_SAMPLE_V1":
            if sample is not None:
                yield sample
            sample = dict(values, frames=[])
        elif sample is None:
            raise ValueError(f"Missing sample header before line {index}")
        elif key == "ML_FRAME_V1":
            sample["frames"].append(values)
        else:
            if key in sample:
                raise ValueError(f"Duplicate {key} in sample on line {index}")
            sample[key] = values
    if sample is not None:
        yield sample


def summarize(lines, run=None):
    rows = [s for s in read_samples(lines) if "ML_TIMING_V1" in s]
    if not rows:
        raise ValueError("Enable Log frame gaps in Live Metrics and reconnect.")
    if run is None:
        run = rows[-1]["run"]
    rows = [s for s in rows if s["run"] == run and not s["warmup"]]
    if not rows:
        raise ValueError("No measured samples for this run. Check the run number or finish warm-up.")
    timings = [s["ML_TIMING_V1"] for s in rows]
    for i, (s, t) in enumerate(zip(rows, timings)):
        if (not t["duration_ms"] or not 0 <= t["over100"] <= t["over50"] <= t["over33"] <= t["accepted"]
                or t["events"] != min(3, t["over33"]) or s["mode"] != rows[0]["mode"]
                or (i and s["seq"] <= rows[i-1]["seq"])):
            raise ValueError(f"Inconsistent timing counters in sample {s['seq']}")
        ingress = s.get("ML_INGRESS_V1")
        if ingress and (ingress["drop_counter"] not in (0, 1)
                        or (ingress["drops"] and not ingress["drop_counter"])
                        or (ingress["peak_media_us"] and not ingress["peak_step"])):
            raise ValueError(f"Inconsistent ingress counters in sample {s['seq']}")
        if sum(f["peak"] for f in s["frames"]) > 1 or (t["over33"] and not s["frames"]):
            raise ValueError(f"Missing or inconsistent frame data in sample {s['seq']}")
    def total(name):
        return sum(t[name] for t in timings)
    seconds = total("duration_ms") / 1000
    peaks = [(s, f) for s in rows for f in s["frames"] if f["peak"]]
    out = dict(run=run, mode=rows[0]["mode"], windows=len(rows), first=rows[0]["seq"],
               skipped=rows[-1]["skipped"], seconds=seconds, fps=total("accepted")/seconds,
               mbps=total("bytes")*8e-6/seconds, over33=total("over33"),
               over50=total("over50"), over100=total("over100"),
               jitter_ms=total("jitter_sum_us")/1000/total("jitter_n") if total("jitter_n") else None)
    if peaks:
        sample, peak = max(peaks, key=lambda pair: pair[1]["gap_us"])
        out.update(peak=peak, seq=sample["seq"], rx=sample.get("ML_PACKET_V1"),
                   ingress=sample.get("ML_INGRESS_V1"))
    return out


def describe(r):
    lines = [f"Run {r['run']} mode {r['mode']} | {r['windows']} retained samples from #{r['first']}"
             f" | {r['seconds']:.2f} s | {r['skipped']} skipped by logger",
             f"Accepted {r['fps']:.3f} FPS | video {r['mbps']:.2f} Mbps",
             f"Over 33.33 / 50 / 100 ms (overlapping)  {r['over33']} / {r['over50']} / {r['over100']}"]
    if r["jitter_ms"] is not None:
        lines.append(f"Mean absolute arrival interval error {r['jitter_ms']:.2f} ms")
    if "peak" in r:
        f = r["peak"]
        lines.append(f"Longest gap {f['gap_us']/1000:.3f} ms in sample {r['seq']}, frame {f['frame']}")
        labels = ["arrival", "assembly", "queue", "prepare", "feed"]
        lines.append(" | ".join(f"{k} {f[k+'_us']/1000:.3f} ms" for k in labels))
        if r.get("ingress"):
            span = r["ingress"]
            ticks = span["peak_media_us"]
            if ticks and span["peak_step"]:
                lines.append(f"Media timeline advanced {ticks/1000:.3f} ms over "
                             f"{span['peak_step']} frame numbers. This excludes transport time.")
            else:
                lines.append("Media timestamp difference unavailable for this pair.")
            if not r["rx"] and span["packets"]:
                lines.append(f"Maximum gap at packet processing {span['app_gap_us']/1000:.3f} ms")
            if span["stamps"]:
                drops = str(span["drops"]) if span["drop_counter"] else "unavailable"
                lines.append(f"TV socket sample with {span['stamps']} timestamps"
                             f" | longest arrival gap {span['kernel_gap_us']/1000:.3f} ms"
                             f" | longest wait for app read {span['read_lag_us']/1000:.3f} ms"
                             f" | socket drops {drops}")
            else:
                lines.append("TV socket timestamps unavailable for this sample.")
            lines.append("Packet maxima cover the same sample and may refer to different frames.")
        if r["rx"]:
            rx = r["rx"]
            lines.append(f"Same sample, maximum packet silence {rx['silence_us']/1000:.3f} ms"
                         f" | sequence holes {rx['holes']} | reconstructed packets {rx['repaired']}")
        lines.append("Arrival is an interval. Packet and frame windows can straddle a sample boundary.")
    else:
        lines.append("No accepted frame pair was recorded. Use a longer sample.")
    return "\n".join(lines)


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("file", type=Path)
    parser.add_argument("--run", type=int, help="Connection number, defaulting to the latest timed run")
    options = parser.parse_args()
    try:
        with options.file.open(encoding="utf8") as source:
            print(describe(summarize(source, options.run)))
    except (OSError, ValueError) as exc:
        parser.error(str(exc))
