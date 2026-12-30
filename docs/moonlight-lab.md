# Moonlight Lab for webOS

This branch builds the separate **Moonlight Lab** app, version 1.0.0.
The webOS package and application ID are both `local.moonlight.lab`.
The upstream client uses `com.limelight.webos`. Leave that app installed.
Lab uses its own `conf-lab` and `cache-lab` directories under its application home.
Pair your computer in Lab separately. Enter the PIN only in the host's pairing interface.
Leave the original client's pairing files and keys in place.

## Settings → Moonlight Lab

Close Settings to save changes. Start a new stream to use the selected options.

| Setting | Default | What changes |
| --- | --- | --- |
| Limit repeat keyframe requests | On | During one loss episode, send the first request immediately, then wait at least 200 ms between loss retries. Turning this off restores the unthrottled retry path. |
| Count unique frames | On | The overlay omits duplicate and late frame numbers from received FPS. Off counts every arrival. Both modes protect the gap calculation against wraparound. |
| Skip redundant decoder refresh | On | After the decoder was busy, skip the extra request if the first accepted frame is already a keyframe. Off asks again. |
| Show video bitrate | On | Open the performance panel to see compressed video Mbps next to received FPS. |
| Benchmark log (#640) | Off | Collect raw frame counts, copy and feed call times, network round trips and available latency data, even with the panel closed. |
| Bitrate and recovery history | Off | Record video bytes, Mbps, frame-number gaps, decoder pauses and keyframe requests. |
| App CPU and memory log | Off | Record Lab process CPU and resident memory. More than one fully occupied CPU core can yield a value above 100%. |

## Investigate a quality change

1. Enable the three logs. Use the same resolution, target bitrate, codec, game scene and camera movement in each run. Keep the host and network settings fixed.
2. Note the time of any visible breakup. Repeat the same camera movement each minute. Static scenes can use fewer bits without losing quality.
3. Use the developer connection to copy only `conf-lab/lab-stream.log` from Lab before starting the next logged stream. Do not share the entire configuration directory.
4. Change one option at a time. Try the keyframe limit first if the picture freezes after gaps, or the decoder refresh setting if the problem follows a resolution or HDR transition.

Each logged stream replaces the previous log at video open. The file stops growing at 1 MiB. All logging is local and opt-in. The Lab log contains numerical measurements only. Turning logging off leaves the last file in place. A sample covers roughly one second of arriving video. Long stalls delay the next report and a final incomplete window is omitted.

- `ML_VIDEO_V1` reports compressed video Mbps as bytes × 0.008 / elapsed milliseconds. For example, 3,000,000 bytes over 1,000 ms gives 24 Mbps. This excludes audio and transport overhead. Gaps can include frames withheld during recovery. A gap by itself cannot identify a Wi-Fi problem. `loss_idr` counts requests at the retry site. `decoder_idr` counts refreshes on resume or explicit decoder request.
- `ML_PROCESS_V1` reports process CPU time divided by elapsed time and RSS in KiB. A negative number means no measurement, including CPU usage in the first window. These counters cannot establish temperature or thermal throttling.
- `ML_BENCH_V1` follows [upstream PR #640](https://github.com/mariotaku/moonlight-tv/pull/640) from [repparw at 0635307](https://github.com/repparw/moonlight-tv/tree/063530714eb5b39256e8a3ba2b3815670332d2f2). The parser and tests in `tools/benchmark` are adapted from that revision. Lab selects telemetry at runtime. V1 counts decoder input units including repeats for consistency with the original parser. The optional unique-frame filter applies to the overlay. Decoder submissions can differ from actual panel refreshes. Decoder latency of -1 means unavailable. The V1 host average divides by all received units, while the overlay uses only valid latency reports.

For a single recorded run with at least 20 benchmark windows, use the following from the project root.

```sh
python3 -c "import sys; sys.path.insert(0,'tools/benchmark'); from compare import summarize_run; print(summarize_run('lab-stream.log'))"
```

For matched runs from two different commits, use `python3 tools/benchmark/compare.py --help`. Keep the actual commit IDs. The comparison tool expects five logs per revision by default.

## Offline screen

The launcher reserves the sidebar's full travel distance when sizing the host card. The explanation wraps inside a scrollable text area and the actions keep a separate row. Select a known offline host with the sidebar open, then move focus to the actions. Verify both buttons remain visible. Selecting **Wake** sends a Wake-on-LAN packet. **Retry** asks the client to check the host again. Checking the layout requires neither action.

## Build and verify

Use a Linux webOS ARM Buildroot SDK, CMake, gettext and `ares-package` with ARM support. The Lab package was built in Release mode with GCC 12.2.0 and CMake 3.28.3. Point `TOOLCHAIN_FILE` at the SDK's `share/buildroot/toolchainfile.cmake`. Keep `MOONLIGHT_LIMIT_IDR_RETRIES` enabled at compile time so the runtime switch is available.

```sh
git submodule update --init --recursive
./scripts/webos/easy_build.sh -DCMAKE_BUILD_TYPE=Release -DMOONLIGHT_LIMIT_IDR_RETRIES=ON
```

The output is `dist/local.moonlight.lab_1.0.0_arm.ipk`. Inspect the package identity before installing. Use the following host tests from the repository root.

```sh
cmake -S tests/app/lab -B build/lab-tests
cmake --build build/lab-tests
ctest --test-dir build/lab-tests --output-on-failure
python3 -m unittest discover -s tools/benchmark
```

The LVGL checks exercise 720p, 1080p and 2160p with both sidebar positions and a long diagnostic. The synthetic replay exercises stock, limited and runtime-disabled loss retries. These checks do not measure a live network or the TV's hardware decoder.
