# Moonlight Lab for webOS

Two **unofficial** webOS configurations are available. The package name determines which app is replaced.

| Build | App ID | Version | Effect |
| --- | --- | --- | --- |
| Moonlight Lab (default) | `local.moonlight.lab` | 1.0.0 | Separate app using `conf-lab` and `cache-lab`. Pair your computer separately. |
| Moonlight Lab Main (explicit opt-in) | `com.limelight.webos` | 1.0.0 | Replaces the installed standard client. Reuses its `conf` and `cache` paths. |

Both variants now use Lab release number **1.0.0**. Main shares an ID with 1.6.38 and reports a lower version. Do not assume that webOS will accept the downgrade or retain data. Never uninstall to force the update. The independent package uses a different ID from Main, requires separate pairing and shares the version number of an older experiment. Verify the package hash and check for the new video options. Keep all pairing files on the TV.

The webOS interface uses English in this build. It ignores system and saved language choices for rendering and keeps the existing preference for later versions. Host and game names come from the computer. They can still contain characters that the TV cannot display.

## Navigation and touch

On an ordinary launch the left sidebar stays expanded, including when a computer was previously selected. Use Right or select the PC to move into its app list. Back returns to the sidebar. Explicit game shortcuts can still start the game.

The Lab page has two fixed columns. Move between them with Left and Right, use Up and Down to select an item, then press OK. Left from the first column returns to the sidebar. A tap changes the selected option. Touch dragging scrolls longer settings pages.

The webOS input path accepts a single finger in menus. During a stream, a host advertising native touch receives up to ten separate contacts. Other hosts get one absolute mouse pointer with press, drag and release. View-only mode prevents forwarding touches. An open overlay handles input locally. Opening it also cancels held remote contacts.

Select **Fast menus** to read the mean and maximum of the last 32 menu input-to-frame observations when available. Measurements run from the SDL event timestamp of a direction press or finger down through return from the next SDL present call. Another press before that frame replaces the pending observation. Delays over two seconds are excluded. Display scan-out, network and game latency are outside this measurement. Toggling Fast menus clears the history. Samples stay in RAM without coordinates or button codes.

## Settings → Moonlight Lab

Close Settings to save. Reopen Settings to apply menu changes. Streaming options apply on the next connection.

| Setting | Default | What changes |
| --- | --- | --- |
| Fast menus | On | Skip sidebar slides and cover zoom, snap to focused settings, schedule refresh on direction presses and avoid repeat cursor requests. |
| Keyframe retry limit | On | During one loss episode, send the first request immediately, then wait at least 200 ms between loss retries. Turning this off restores the unthrottled retry path. |
| Unique frame count | On | The overlay omits duplicate and late frame numbers from received FPS. Off counts every arrival. Both modes protect the gap calculation against wraparound. |
| Decoder recovery | On | After the decoder was busy, skip the extra request if the first accepted frame is already a keyframe. Off asks again. |
| Video bitrate | On | Open the performance panel to see compressed video Mbps next to received FPS. |
| Benchmark #640 | Off | Collect raw frame counts, copy and feed call times, network round trips and available latency data, even with the panel closed. |
| Bitrate history | Off | Record video bytes, Mbps, frame-number gaps, decoder pauses and keyframe requests. |
| App CPU and memory | Off | Record Lab process CPU and resident memory. More than one fully occupied CPU core can yield a value above 100%. |

## Additional settings in 1.0.0

The following switches default to off. The eight switches under Moonlight Lab retain their positions.

| Page | Option | Behavior |
| --- | --- | --- |
| Video Settings | Queue video on a separate thread | Each new connection uses either the direct receive callback or the bounded queue and decoder thread in moonlight-common-c. The SS4S decoder is unchanged. Queuing can increase latency or trigger recovery if the queue fills. |
| Video Settings | Show performance stats at stream start | Pin the panel when the stream opens. The pin can hide it for the current session. |
| Host Settings | Keep trying to connect after Wake-on-LAN | Press Wake to start. After the initial probe, check at three-second intervals for up to two more minutes. One request can be outstanding. Cancel stops future checks. No extra wake packet is sent. |

Video history includes `queued` (0 for direct, 1 for queued) and `max_wait_us`, the longest interval in microseconds between common-c enqueue and callback start in that window. The measurement includes scheduling delays and excludes time spent in the current copy and feed. This is separate from decoder latency and display latency. Compare these fields, frame gaps, bitrate, RTT and decoder pauses with only the queue option changed.

The connection warning now passes through per-session state. Only the UI thread touches LVGL. A clear event from the core hides the warning. A network fault can still leave the warning visible if the core reports no recovery.

## Investigate a quality change

1. Enable the three logs. Use the same resolution, target bitrate, codec, game scene and camera movement in each run. Keep the host and network settings fixed.
2. Note the time of any visible breakup. Repeat the same camera movement each minute. Static scenes can use fewer bits without losing quality.
3. Use the developer connection to copy only `conf-lab/lab-stream.log` from Lab or `conf/lab-stream.log` from Main before starting the next logged stream. Do not share the entire configuration directory.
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
./scripts/webos/easy_build.sh -DCMAKE_BUILD_TYPE=Release -DMOONLIGHT_LIMIT_IDR_RETRIES=ON -DMOONLIGHT_LAB_IN_PLACE=OFF
```

For a separate app, explicitly pass `-DMOONLIGHT_LAB_IN_PLACE=OFF` when reusing an existing build directory. The standalone output is `dist/local.moonlight.lab_1.0.0_arm.ipk`. Only if you want to replace the original client, build in another directory with the following command.

```sh
CMAKE_BINARY_DIR=build/webos-lab-main ./scripts/webos/easy_build.sh -DCMAKE_BUILD_TYPE=Release -DMOONLIGHT_LIMIT_IDR_RETRIES=ON -DMOONLIGHT_LAB_IN_PLACE=ON
```

The in-place package is `dist/com.limelight.webos_1.0.0_arm.ipk`. Verify app identity before installing. Use the following host tests from the repository root.

```sh
cmake -S tests/app/lab -B build/lab-tests
cmake --build build/lab-tests
ctest --test-dir build/lab-tests --output-on-failure
python3 -m unittest discover -s tools/benchmark
```

The LVGL checks exercise 720p, 1080p and 2160p with both sidebar positions and a long diagnostic. The menu test also cycles through all eight focus positions across 100 page replacements per resolution. It checks that removing a focused control cannot write to an already deleted description label. The synthetic replay exercises stock, limited and runtime-disabled loss retries, plus queue overflow and recovery with a simulated handoff. These checks do not measure a live network or the TV's hardware decoder.

## Sources for the 1.0.0 changes

The base of this work is [mariotaku/moonlight-tv at e2086645](https://github.com/mariotaku/moonlight-tv/tree/e208664566695fe9bb374c8f1df91c1583aaf24a). The previous Lab revision is 1f1656b9. These attributions cover selected code, tests, and design references. No upstream workflows were imported.

| Contributor | Source | Lab adaptation |
| --- | --- | --- |
| Zeyckler | [#616](https://github.com/mariotaku/moonlight-tv/pull/616) c62bdc5e and [#623](https://github.com/mariotaku/moonlight-tv/pull/623) 2331070d | Restore only the start-pinned preference on top of #659. Limit concurrent wake checks and invalidate requests when leaving a view. |
| repparw | [#662](https://github.com/mariotaku/moonlight-tv/pull/662) 0e0e7809, [#665](https://github.com/mariotaku/moonlight-tv/pull/665) 934f926e and [#676](https://github.com/mariotaku/moonlight-tv/pull/676) 8d67dac5 | Drain pending wheel input, use the pressed-key list for text input, and notify newly opened controllers by instance ID. |
| AlisonQueiroz | [#669](https://github.com/mariotaku/moonlight-tv/pull/669) 95f98c67, [#670](https://github.com/mariotaku/moonlight-tv/pull/670) 81682aee, [#671](https://github.com/mariotaku/moonlight-tv/pull/671) d35b607e, [#672](https://github.com/mariotaku/moonlight-tv/pull/672) f4350f53, [#673](https://github.com/mariotaku/moonlight-tv/pull/673) 2790b75a, [#674](https://github.com/mariotaku/moonlight-tv/pull/674) 46fadb72 | Apply the overlapping #670 via #674. Take host snapshots, handle cancelled app loads, detach obsolete cover requests, close the keyboard and check main-thread dispatch. Extend snapshots to pairing, wake and cover downloads. |
| Levvine | [#675](https://github.com/mariotaku/moonlight-tv/pull/675) c9a2bd15 | Detect keyboard dismissal even when SDL receives no pointer motion. |
| davey1343 | [32dd5c1b](https://github.com/davey1343/moonlight-tv-app-select/commit/32dd5c1b3120d5a2b4df38eb8b5b2eadeb1a4e7d) | Use the built-in common-c worker as an opt-in comparison. Preserve other flags, use an atomic retry counter, and log maximum wait. |
| AlisonQueiroz | [8954edc6](https://github.com/AlisonQueiroz/moonlight-tv/commit/8954edc6a2654035f24e2e864e8cc552494bc891) | Avoid binding the same loaded cover again at the same dimensions. Retain retries for placeholders. |

[Issue #374](https://github.com/mariotaku/moonlight-tv/issues/374) describes StanbyME touch input. [#532](https://github.com/mariotaku/moonlight-tv/issues/532) and [#628](https://github.com/mariotaku/moonlight-tv/issues/628) motivate warning and cover lifetime checks. These reports describe symptoms and have not been reproduced on this TV with 1.0.0.

## Engine boundaries

The client still uses moonlight-common-c for GameStream, SS4S for the decoder and audio backends, and SDL with LVGL for the UI. The direct and queued modes use a single protocol core. They do not switch pairing stores or codecs. The optional decoder list depends on the libraries available on each TV.

[Hotaru #54](https://github.com/renjfk/hotaru-webos/pull/54) is a PlayStation Remote Play migration. Its session boundary is useful as a design reference. It cannot replace the PC streaming protocol. [moonlight-common-rust](https://github.com/MrCreativ3001/moonlight-common-rust) is a separate protocol candidate. A future adapter needs an ARM build, standalone pairing tests, video recovery and input parity before it can be offered. [Moonlight Web Stream](https://github.com/MrCreativ3001/moonlight-web-stream) requires a web service. Neither candidate is linked by this build.
