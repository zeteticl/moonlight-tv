"""Optional Windows Sunshine NVENC sampler. Only returns this process's measurements."""
import argparse
import ctypes as ct
import json
import os
from pathlib import Path
import time


class Session(ct.Structure):
    # nvmlEncoderSessionInfo_t from NVIDIA's public nvml.h.
    _fields_ = [(key, ct.c_uint) for key in (
        "session", "pid", "vgpu", "codec", "width", "height", "fps", "latency_us")]


def matching(sessions, pid):
    return [(s.width, s.height, s.fps, s.latency_us) for s in sessions
            if s.pid == pid and 0 < s.width <= 16384 and 0 < s.height <= 16384
            and s.fps < 1000 and s.latency_us <= 10_000_000]


def sample(pid, seconds, alive, output):
    """Append relative microseconds, width, height, average FPS and latency in us."""
    if os.name != "nt" or pid <= 0 or not 1 <= seconds <= 600:
        return "unsupported"
    try:
        nv = ct.WinDLL(str(Path(os.environ["SystemRoot"]) / "System32" / "nvml.dll"))
        if nv.nvmlInit_v2():
            return "unavailable"
        try:
            total = ct.c_uint()
            if nv.nvmlDeviceGetCount_v2(ct.byref(total)):
                return "unavailable"
            devices = []
            for idx in range(min(total.value, 16)):
                handle = ct.c_void_p()
                if not nv.nvmlDeviceGetHandleByIndex_v2(idx, ct.byref(handle)):
                    devices.append(handle)
            slots = (Session * 64)()
            start = time.perf_counter_ns()
            while alive() and (now := time.perf_counter_ns() - start) < seconds * 1_000_000_000:
                for gpu in devices:
                    count = ct.c_uint(len(slots))
                    if nv.nvmlDeviceGetEncoderSessions(gpu, ct.byref(count), slots):
                        continue
                    for row in matching(slots[:count.value], pid):
                        output.append((now // 1000, *row))
                time.sleep(.2)
        finally:
            nv.nvmlShutdown()
    except (AttributeError, OSError):
        return "unavailable"
    return "ok" if output else "no matching encoder"


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description="Sample an active Sunshine NVENC process. No frame contents are read.")
    parser.add_argument("--pid", required=True, type=int)
    parser.add_argument("--seconds", type=int, default=120, choices=range(1, 601), metavar="1..600")
    args = parser.parse_args()
    rows = []
    status = sample(args.pid, args.seconds, lambda: True, rows)
    print(json.dumps(dict(status=status, columns=["us", "width", "height", "avg_fps", "avg_encode_us"], samples=rows)))
