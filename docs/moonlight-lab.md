# Moonlight Lab for webOS

Two **unofficial** webOS configurations are available. The package name determines which app is replaced.

| Build | App ID | Version | Effect |
| --- | --- | --- | --- |
| Moonlight Lab (default) | `local.moonlight.lab` | 3.8.1 | Separate app using `conf-lab` and `cache-lab`. Pair your computer separately. |
| Moonlight Lab Main (explicit opt-in) | `com.limelight.webos` | 3.8.1 | Replaces the installed standard client. Reuses its `conf` and `cache` paths. |

Main updates the original client in place. Check the package ID and version before installing. A webOS update can require pairing again. Never uninstall to force an update. The separate Lab build has its own settings and needs its own pairing. Keep pairing files on the TV.

The webOS interface uses English in this build. It ignores system and saved language choices for rendering and keeps the existing preference for later versions. Host and game names come from the computer. They can still contain characters that the TV cannot display.

## Optimize

Select **Settings > Stream > Optimize** and reconnect. High quality targets 1080p at 60 FPS and 20 Mbps with H.265 when available. The target respects decoder limits. Custom picture values and pairing stay intact.

This selects C Low Delay, Matched bitrate, 60 FPS guard, early recovery and catch-up. It turns off Auto Engine, Auto Test, stick sweeps, adaptive bitrate and detailed stream logging. To choose a different engine, turn off Use recommended connection in Moonlight Lab > Engines.

Rust now requests a keyframe after 500 ms even if no initial request was sent. A silent host may still fail to deliver video.

## Dual Core 3.8.0

**Moonlight Lab / Tuning** adds two switches, enabled by default.

* Early keyframe request checks every 60 ms with the watchdog on. During playback, a 220 to 749 ms stall can trigger one request. Early requests have a 1.2 second cooldown. Fast recovery retains its own 750 ms check. A request cannot deliver a missing frame while packets are unavailable.
* Drain after a long pause skips optional pacing for eight submissions after a gap longer than six frame periods. Reference checks remain active. Direct modes already skip pacing.

**Tests & Logs / Live Metrics** adds two options that require Log frame gaps.

* Compare media and arrival times records ML_PATH_V1. For accepted gaps above 50 ms, count adjacent frames with a media step of at least 40 ms, arrival spacing more than 30 ms over the media step, skipped frame numbers and local waits over 30 ms. Indicators can overlap.
* Adaptive FEC advice records ML_FEC_V1. From a 20% Sunshine baseline, compare 25% on the next PC trial only after five or more packet windows with at least two windows showing both missing frames and sequence holes beyond late or repaired packets. Keep the baseline if logging skipped samples or a packet pause reached 180 ms. More parity costs video bandwidth. The TV cannot change the PC setting.

For an isolated test, run `python tools/benchmark/sunshine.py tv.log --sunshine host.log --sunshine-2025-122` with one matching connection per file. Keep verbose logs private. Only use the version flag for Sunshine v2025.122.141614, whose [packet writer](https://github.com/LizardByte/Sunshine/blob/v2025.122.141614/src/stream.cpp#L1433-L1436) divides microseconds by integer 11. The standard TV display uses nominal 90 kHz. [Log timestamps](https://github.com/LizardByte/Sunshine/blob/v2025.122.141614/src/logging.cpp) are asynchronous. They cannot establish when packets leave hardware. Use the frame numbers to compare intervals, never absolute clocks.

On Windows, `python tools/benchmark/nvenc.py --pid PID --seconds 120` samples moving averages for the selected Sunshine encoder. Replace PID with the temporary host process ID. Missing samples mean unavailable. One slow frame may be hidden by averaging.

## Dual Core 3.7.0 — Finding video stalls

1. Open **Settings → Tests & Logs → Live Metrics** and enable **Log frame gaps**. Reconnect and repeat the same scene. Logging stays on until you turn it off.
2. After disconnecting, check **Last logged connection**. At 60 FPS, frames would normally reach the player about 16.7 ms apart. A high average FPS can hide a long pause followed by a burst. Check the longest gap and the count above 100 ms as well.
3. For a deeper check, run the [timing log reader](#interpret-a-timing-log). Compare the peak frame with its media timestamp and the surrounding packet samples. For example, if two consecutive frame numbers are 900 ms apart on the media timeline, check PC capture and encoding first. If the media advanced only 17 ms, check packet arrival and local processing next. The log cannot locate every pause or measure physical display refresh.

The new counters are part of **Log frame gaps**. They work without enabling other logging options. Common C uses optional socket timestamps on supported Linux builds. Unsupported sockets keep the standard receive path. The Rust receiver records packet processing times and the media timeline. Neither mode captures packet contents in this log.

## Dual Core 3.6.0 — Grouped Settings and playback tuning

On the TV, the left list has seven categories. Down from Stream moves the highlight to Host Settings and leaves Stream at the top. The list scrolls only far enough to expose a row that would otherwise be clipped. Press Right or OK to enter a category. Move between its headings with Left and Right, then press Down or OK to use the controls. Tap a heading to open it directly. The narrow icon-only layout still lists individual pages.

| Category | Pages |
| --- | --- |
| Stream | Quality, Video, Audio |
| Host Settings | PC options |
| Controls | Input, Touch |
| Moonlight Lab | Quick, Engines, Recovery, Tuning |
| Tests & Logs | Auto Test, Live Metrics |
| Interface | Performance, Layout |
| About | Version and credits |

Open **Moonlight Lab → Tuning** to adjust the following switches. Changes apply to the next connection. To compare one change, keep the same PC, game scene, codec, target FPS and bitrate.

| Switch | Default | Effect and limits |
| --- | --- | --- |
| Auto Engine | Off | After a successful Auto Test with at least two comparable results, use the best tested mode for the same PC and game until exit or a new test. Resolution, target FPS, target bitrate and bitrate budget must match. Auto audio follows the test. A different explicit audio setting, an unsupported Rust host or an invalid comparison leaves the regular choice in place. This does not force a codec. |
| Frame pacing | On | Allows short waits for early frames on the decoder worker in C Adaptive, C Smooth, Rust Adaptive and Rust Recovery. Turning it off keeps dependency recovery active. The 60 FPS guard still limits waits to 1 ms when enabled at 60 FPS. |
| Adaptive jitter buffer | On | Adjusts the optional wait within the existing queue. The smoothed timing error weights the prior estimate by 7/8 and the new absolute interval error by 1/8, with each error capped at 32 ms. No extra queue is allocated. |
| Catch up after FEC repair | On | When Common C reconstructs missing data, skip up to three pacing waits in Adaptive or Smooth. FEC itself stays enabled. This works with logging off. |
| Rust queue catch-up | On | Avoid waiting on the first three jobs after backlog, and on a keyframe and its successor. From 3.7.0, after a pause longer than three frame periods, clear the jitter estimate and skip waits for the returning frame and the next three. Standard and Low Delay have no intentional wait. |
| Fast recovery | Off | With the watchdog enabled, request a keyframe on the first check after 750 ms of stalled playback. From 3.7.0, retry once at 2.5 s if the same stall continues. A new frame resets this limit. Initial startup keeps the 2.5 s threshold. Checks normally run every 250 ms. |
| Smart bitrate | On | Requires Adaptive bitrate under Recovery. Wait for three poor samples before reducing the requested rate by 10%. With at least 10% missing frames, the regular two-sample rule and priority-based reduction apply. The host must support live rate changes. |
| Extra CPU savings | Off | With Reduce idle polling on, target a 6 ms input poll period after two idle seconds. Input returns polling to the fast path. The first input may take longer to register. |

For a manual mode comparison, turn off Auto Engine and Use recommended connection, then set the engine profile to Manual. Auto Test always runs its own mode plan. Choosing Apply video mode or Next mode disables Auto Engine so the explicit selection takes effect.


## Dual Core 3.5.0 — Frame timing

Open **Settings → Tests & Logs → Live Metrics → Log frame gaps**, then reconnect. After you disconnect, **Last logged connection** shows the longest interval between successful player submissions and how many were above 33.33, 50 and 100 ms. A 112 ms gap counts once in each column. The interval includes time waiting for the next frame. The panel may still delay or discard a frame. Logging starts off, stays on this TV and shares the existing 1 MiB limit with other logs. Leaving this switch off still gives the longest gap and the count above 50 ms in Auto Test results.

**Settings → Moonlight Lab → Tuning** also includes these two controls. Both start enabled.

* **Catch up after a burst** skips optional smoothing until spacing returns to at least three quarters of a frame period. In Common C Adaptive, Low delay and Smooth, a falling queue depth together with a shorter queue wait resets the backlog counter. Sustained backlogs still request a fresh keyframe. Direct and Rust keep their existing delivery paths.
* **Reduce idle polling** targets a 3 ms main-loop interval after 500 ms without controller, keyboard, mouse or touch input. The first input may take up to about 2 ms longer to notice. Switch this off to keep the 1 ms delay. The video and audio workers use separate threads. Hidden performance panels skip audio timing work unless logging or Auto Test needs it.

Choose **Tests & Logs → Auto Test → Next test → Selected mode - 10 min** for a shorter endurance check. Turn on **Run once on the next stream** and use the same scene for both versions. Auto Test excludes the warm-up and compares early and late portions of the run. Over 100 ms between accepted frames now counts towards the stall score even when the arrival percentile stays low. Temperature and CPU frequency still require **Moonlight Lab → Quick → App CPU and memory** and readable hardware sensors. An unavailable reading cannot establish overheating.

### Repeatable motion on Windows

Build the silent, full-screen test animation on the Sunshine PC with MinGW. Close private windows and silence notifications before sharing the desktop. Start a view-only stream and use Escape on the PC to close the animation. The program draws locally, reports source draw counts to stdout and never connects to the TV itself.

```sh
g++ tools/benchmark/motion35.cpp -O2 -static -lopengl32 -lgdi32 -lwinmm -o motion35.exe
./motion35.exe 640 --continuous
```

Omit `--continuous` for repeated 10-second phases of still, cruise and fast pan. Use the same options, resolution, codec, bitrate and duration for comparisons.

### Interpret a timing log

Run `python tools/benchmark/timing.py lab-stream.log` on an exported log. Add `--run 2` for the second connection. The tool sums accepted frames and bytes over the retained measured duration. The first retained sequence and the skipped count help identify incomplete history. The TV summary covers all successfully logged samples in a connection, including those later removed by rotation.

* `ML_TIMING_V1` counts accepted bytes and overlapping gaps above 33,333, 50,000 and 100,000 microseconds. The mean absolute arrival interval error is the sum of absolute differences from the target frame period divided by the number of valid arrival intervals. This includes source pacing and missing frames.
* `ML_FRAME_V1` records the longest interval per sample and up to the first three above 33,333 microseconds. A peak that is also one of those three is written once. Arrival measures spacing between the first packets of consecutive accepted frames. Assembly, queue, preparation (including intentional waits) and feed are durations for the current frame. Missing arrival or host timestamps can give zero. These numbers cannot be added to estimate input delay.
* `ML_INGRESS_V1` pairs the sample's longest frame gap with `peak_step` (advance in frame numbers) and `peak_media_us` (advance in 90 kHz video timestamps converted to microseconds). Zero can mean unavailable. A step above one can include skipped frames. Media timestamps do not measure when packets left the PC.
* `app_gap_us` is the longest interval between video packet observations in the receiving code. When `stamps` is positive, Common C also reports the largest gap between kernel timestamps (`kernel_gap_us`) and the largest delay before the app read a packet (`read_lag_us`). These use the TV wall clock and can be affected by clock changes. Peaks may involve different packets, even in adjacent samples. Check `drop_counter` before interpreting `drops`. A value of 1 indicates that the socket overflow counter is supported. Zero observed overflows cannot rule out loss elsewhere.
* `ML_PACKET_V1` covers Common C video packets at the queue input. Sequence holes may include parity or late arrivals. The repair count tracks reconstructed data packets accepted into the FEC queue. Block-to-repair measures from the start of that block through recovery, including transport time. Packet counters and frame events can land in adjacent windows. A long packet silence with little player time narrows the investigation to the source, transport or receiving thread. It cannot distinguish them on its own.

## Dual Core 3.4.0 — Stream presets

Open **Settings → Stream → Quality → Preset**. Tap a choice or move left or right and press OK. Close Settings to save and reconnect to apply. The names and video targets follow Hotaru. Moonlight handles frame pacing separately.

| Preset | Quality | Codec | Bitrate target |
| --- | --- | --- | --- |
| 720p60 | 1280 × 720 at 60 FPS | H.264 | 10 Mbps |
| Balanced | 1920 × 1080 at 60 FPS | H.265 preferred | 10 Mbps |
| High quality | 1920 × 1080 at 60 FPS | H.265 preferred | 20 Mbps |
| Custom | Saved resolution and FPS | Saved Stream settings | Saved bitrate |

New installs and upgrades without a saved preset start with **High quality**. If fast turns stutter, try **Balanced**. The three fixed presets use SDR and allow H.264 fallback. The decoder and an enabled adaptive bitrate cap can lower the requested values. Scene complexity and the recovery budget affect measured Mbps. **Custom** restores the saved picture settings. Auto Test can request its own 1080p60 comparison without changing them.

**Settings → Moonlight Lab → Engines → Use recommended connection** starts on. Normal play uses Common C Low delay, 60 FPS guard and the Matched bitrate budget. This is a fixed starting point based on a StanbyME test. It does not measure a new network on startup. Turning it off restores your saved mode, guard, budget and engine profile. Auto Test uses its own mode plan and saved controls. Applying a result or cycling Next mode switches off the recommendation so the chosen mode takes effect.

## Dual Core 3.3.0 — Compare 1080p60 on a paired PC

In **Tests & Logs → Auto Test**, enable **Run once on the next stream**, **Use 1080p60 for Auto Test** and **Include four Rust modes**. Start a repeating scene on Sunshine. The comparison requests 1920 × 1080 at 60 FPS with a 20 Mbps target, SDR, and HEVC or H.264. Hardware limits still apply. The host may encode fewer bits for a static picture. This option starts off and affects Auto Test sessions only. Applying a winning mode leaves your regular resolution, frame rate and bitrate unchanged.

The result screen counts frames accepted by the player. A 60 Hz display alone cannot confirm how many distinct frames reached the panel. At 60 FPS, check the lowest sample, how many samples were below 57 FPS, and how many frames took longer than one frame period (16.67 ms) to submit. Each sample lasts about a second. For equal scores the app prefers fewer slow samples as a proportion of all samples, then a smaller share of late submissions, then lower mean submission time. Use the longer retest if the leading modes differ by a point or less.

The 1080p60 test uses Rec. 709 when supported. It requests a keyframe after 2.5 seconds without accepted video. If warm-up is still stalled at eight seconds, the test can reconnect once to the same paired host and running game. Automatic stick movement disables that retry. A completed row records the restart. Once measurement starts, an extended stall can end a test and cannot trigger a replacement run.

Rust now counts RTP sequence numbers after size and decryption checks and before filtering on video flags. Previous builds could count an intentionally ignored packet as a sequence gap. A gap can still close when a packet arrives late. Inspect the frame gaps and late packet counts together.

## Dual Core 3.2.0 — 60 FPS guard

**Settings → Moonlight Lab → Engines → 60 FPS guard** starts enabled. It takes effect on the next connection at 60 FPS. It leaves the chosen resolution, bitrate, codec, core and host settings alone. To compare, play the same scene twice at the same settings and switch only the guard.

* Both engines pass a validated single contiguous video unit straight to the synchronous SS4S feed. Split units still use a checked reassembly buffer. At up to 1920 × 1080 this buffer starts at 128 KiB instead of 2 MiB and grows on demand up to 32 MiB.
* Optional pacing waits are capped at 1 ms. A queue wait of at least 1 ms suppresses the extra delay. After a handoff lasting at least 8 ms, the next eight handoffs run without a pacing delay. Existing keyframe recovery and dependency rules stay active. This guard never drops alternate frames.
* The live panel shows **Input FPS** and **Sent**. Sent counts successful submissions to the player per second. The TV can still buffer or drop frames after submission. **Late** counts accepted handoffs exceeding one frame period in the latest sample, including queue time. At 60 FPS that means more than 16.67 ms. Under this pressure the panel updates at most every two seconds while the counters keep sampling.
* Stream logging or bitrate history adds `ML_FLOW_V1` with target FPS, guard state, sample duration, received and accepted frame counts, borrowed frames, late handoffs and peak handoff time. Divide either frame count by the sample duration in seconds to obtain its rate. Received follows the unique-frame switch. Borrowed counts avoided reassembly copies before the player returns its status.
* Rebuild the Rust archive and client together. The versioned start entry point passes the guard setting to the Rust worker. Prepare the pinned sources again in a clean build directory to apply the offline replay repair-packet timestamp fix.

## Performance & Diagnostics

For manual engine selection, turn off **Use recommended connection** in **Moonlight Lab → Engines**. Choose **Settings → Interface → Layout → Engine profile → Manual**, then **Moonlight Lab → Engines → Streaming core and video mode**. Close Settings to save. Reconnect to apply. Existing Common C selections retain their IDs. The Action, Balanced, Cinema and Auto engine profiles select Common C modes.

The in-place Dual Core build includes five Common C modes (Direct, Queued, Adaptive, Low delay and Smooth) and four experimental Rust modes. For a Sunshine-compatible host, try Rust Standard first. If the connection fails, select **C - Direct** and reconnect. Use Common C for NVIDIA GameStream. Rust uses the same paired PC and does not need another account. Do not unpair to change engines.

| Rust mode | Maximum queued frames | When to try it |
| --- | ---: | --- |
| Standard | 4 | Establish a baseline without intentional pacing. |
| Low Delay | 2 | Prioritize input response. A dependent frame waiting over two frame periods causes a refresh. |
| Adaptive | 5 | If arrivals are uneven, allow up to 3.5 ms of pacing. Discard stale chains after four frame periods. |
| Recovery | 8 | Try after bursts of missing frames. Allow up to 4.5 ms of pacing and request a keyframe after a gap in dependent frames. The stale threshold is seven frame periods. |

Queue limits are capacity, not a target delay. An overflowing video queue invalidates dependent frames until a keyframe. With retry limiting on, Rust Recovery spaces keyframe requests by at least 200 ms and the other Rust modes by 300 ms. The same TV player handles decoding in both cores. A mode cannot guarantee a faster display or a higher bitrate.

### Comparing modes

- **Settings → Tests & Logs → Auto Test → Run offline network test** passes 120 simulated frames per case through the Rust packetizer and receiver. Cases cover clean delivery, 1%, 3% and 5% packet removal, 5 and 20 ms jitter, reordering, and gaps of 3 or 18 frames. The receiver can rebuild missing data using forward error correction. This test uses no game, real network or TV decoder.
- For a live test, enable **Run once on the next stream** and **Include four Rust modes**. Start a game on a paired PC. The client reconnects to the same game between modes, skips three warm-up samples per run and keeps the starting bitrate fixed. Disabling Rust or using NVIDIA GameStream selects five C modes. WebRTC still requires a relay and is skipped.
- Leave both stick options off unless the game is in a safe offline scene. The optional sweeps send real controller input. Opening the menu, using the controller or losing focus cancels movement. View-only blocks it. Disconnect stops testing and leaves the game running on the host.
- Review the results before applying a mode. The score combines smoothness, delay, stability, recovery and app load as described below. It excludes panel delay and perceived sharpness. A recommendation needs comparable complete runs. It does not switch the active engine without your choice.

### Comparing the same workload

- **Video bitrate budget** defaults to Matched. For a 20 Mbps local target both cores request 16 Mbps for the initial video budget and pass 20 Mbps to the compatible Sunshine extension. Remote mode also reserves 500 kbps when possible. Engine default retains the native C or Rust policy. Fixed video requests the whole video budget without that extension. It can leave less room for packet repair and cannot force the encoder to produce a constant bitrate. Auto uses Matched with Sunshine and engine default with NVIDIA. Live comparisons force Matched unless Fixed video is selected.
- **Audio delivery → Auto** uses the separate audio worker for Rust and all comparisons. Regular Common C streams use Direct. An existing explicit audio preference survives an update. When comparing modes on an upgraded TV, check this preference first.
- **Hold bitrate for local or unclear delays** defaults on. When adaptive rate is enabled, evidence of app or decoder pressure and unexplained frame gaps reset the decrease and recovery streaks. High RTT above 45 ms with variation above 12 ms takes priority. Rust sequence gaps are compared with late arrivals and repairs within the sample. This is a heuristic and cannot determine where an individual packet was lost.
- **Panel refresh** accepts 1, 2 or 5 seconds. At measured app CPU of at least 90%, updates are at least two seconds apart. Video sampling continues about once per second. The Settings performance panel measures input to submission, page build and last copy/present time. Physical display time is unavailable.
- **Run offline network test** also applies all nine scheduling policies to each identical Rust receiver trace. The simulated player takes 3 ms per frame with one 85 ms stall at the 60th received frame. Lower waiting time can come at the expense of fewer submitted frames. Both C and Rust use their own pacing rules on this shared input. The C network stack and SS4S decoder are outside this simulation.

### Live tests and results

Choose 15, 30, 60, 120 or 180 seconds per mode. Run a full comparison first. Top two repeats the two highest eligible scores for 15 minutes each. Selected mode tests the manually selected engine for 10 or 30 minutes. These durations exclude warm-up and reconnection. Use the same PC, game and scene. Long tests compare the first and last two minutes, including the mean of the per-window queue peaks. The first slow sample is the first time submitted FPS falls below 90% of target. A scene change or frame limiter can also produce that observation.

A failed handshake stops further attempts on the unavailable core. Some mode-specific startup failures can advance after confirming that the paired PC is still running the same game. Completed rows survive a failed attempt. Failed, skipped, timed out, cancelled and short rows cannot win. Cancellation, interrupted stick movement or inconsistent stream conditions prevent a recommendation. A single-mode stress test gives a report without recommending a winner.

**Details** toggles the five component scores. Each is in the range 0 to 100. The index is the rounded weighted mean. If any completed mode has no CPU, recovery or player latency measurement, the comparison omits that measurement for every mode. Missing values appear as n/a. Recovery measures the interval across a gap or player pause to the next accepted frame. A keyframe acceptance still does not establish when that frame appeared on screen.

| Component | Weight | Calculation |
| --- | ---: | --- |
| Smoothness | 30 | Submitted FPS as a percentage of target, capped at 100, divided by the sum of 1, the stall sample share, the share of samples below 95% of target FPS, the share of submissions over one frame period, and one quarter of the fractional excess of mean P95/P99 over one frame period |
| Latency | 25 | 100 divided by 1 plus mean submit and available player delay in frame periods. Rust includes time waiting in both queues |
| Stability | 20 | 100 times received frames divided by received frames plus five times frame gaps, twice player pauses and twice queue overflows |
| Recovery | 15 | 100 divided by 1 plus mean recovery interval in units of 200 ms |
| Efficiency | 10 | 100 divided by 1 plus mean app CPU in units of 100% and positive resident memory growth in units of 64 MiB |

P95 and P99 average the per-sample percentiles of frame arrival intervals, capped at 100 ms. A stall sample has P99 at the cap, an interval over 1.5 seconds or a watchdog request. The **Your picture rating** choices in Auto Test are manual observations that clear on the next test or exit. They never affect the score. **Save test summaries on this TV** is off by default. It retains up to five short results without host or game names. Switching it off keeps existing entries. Retest runs a comparison on the next stream and clears both stick options. Apply selects only the video mode and Manual preset.

## Navigation and touch

On an ordinary launch the left sidebar stays expanded, including when a computer was previously selected. Use Right or select the PC to move into its app list. Back returns to the sidebar. Explicit game shortcuts can still start the game.

The Quick page under Moonlight Lab has two fixed columns. Move between them with Left and Right, use Up and Down to select an item, then press OK. Left from the first column returns to the sidebar. A tap changes the selected option. Touch dragging scrolls longer settings pages.

The webOS input path accepts a single finger in menus. During a stream, a host advertising native touch receives up to ten separate contacts. Other hosts get one absolute mouse pointer with press, drag and release. View-only mode prevents forwarding touches. An open overlay handles input locally. Opening it also cancels held remote contacts.

Focus a tile on **Moonlight Lab → Quick** to see average, P95 and maximum menu latency over up to 32 recent observations. Measurements run from the first pending direction press or finger down to return from the next SDL present call. Further events can share that frame. This excludes panel scan-out, network and game latency. Samples stay in RAM without touch coordinates or button codes.

## Settings → Moonlight Lab

Close Settings to save. Reopen Settings to apply menu changes. Streaming options apply on the next connection.

| Setting | Default | What changes |
| --- | --- | --- |
| Fast navigation | On | Hold a direction to skip page previews. Press OK to open the highlighted page. |
| Keyframe retry limit | On | During one loss episode, send the first request immediately, then wait at least 200 ms between loss retries. Turning this off restores the unthrottled retry path. |
| Unique frame count | On | The overlay omits duplicate and late frame numbers from received FPS. Off counts every arrival. Both modes protect the gap calculation against wraparound. |
| Decoder recovery | On | After the decoder was busy, skip the extra request if the first accepted frame is already a keyframe. Off asks again. |
| Video bitrate | On | Open the performance panel to see compressed video Mbps next to received FPS. |
| Stream logging (#640) | Off | Collect raw frame counts, copy and feed call times, network round trips and available latency data, even with the panel closed. |
| Bitrate history | Off | Record video bytes, Mbps, frame-number gaps, decoder pauses and keyframe requests. |
| App CPU and memory | Off | Record Lab process CPU, resident memory and available TV sensors. More than one fully occupied CPU core can yield a value above 100%. |

## Earlier settings in 1.0.0

The following switches default to off. The eight switches under Moonlight Lab retain their positions.

| Page | Option | Behavior |
| --- | --- | --- |
| Stream → Video | Queue video on a separate thread | Each new connection uses either the direct receive callback or the bounded queue and decoder thread in moonlight-common-c. The SS4S decoder is unchanged. Queuing can increase latency or trigger recovery if the queue fills. |
| Stream → Video | Show performance stats at stream start | Pin the panel when the stream opens. The pin can hide it for the current session. |
| Host Settings | Keep trying to connect after Wake-on-LAN | Press Wake to start. After the initial probe, check at three-second intervals for up to two more minutes. One request can be outstanding. Cancel stops future checks. No extra wake packet is sent. |

Video history includes `queued` (0 for direct, 1 for queued) and `max_wait_us`, the longest interval in microseconds between common-c enqueue and callback start in that window. The measurement includes scheduling delays and excludes time spent in the current copy and feed. This is separate from decoder latency and display latency. Compare these fields, frame gaps, bitrate, RTT and decoder pauses with only the queue option changed.

The connection warning now passes through per-session state. Only the UI thread touches LVGL. A clear event from the core hides the warning. A network fault can still leave the warning visible if the core reports no recovery.

## Investigate a quality change

1. Under **Settings → Moonlight Lab → Quick**, enable **Stream logging**, **Bitrate history** and **App CPU and memory**. Use the same resolution, target bitrate, codec, game scene and camera movement in each run. Keep the host and network settings fixed.
2. Note the time of any visible breakup. Repeat the same camera movement each minute. Static scenes can use fewer bits without losing quality.
3. End the stream and open **Settings → Tests & Logs → Live Metrics → Last logged connection**. The in-memory summary covers the latest logged connection until you exit the app. If your developer account can read the private log, copy only `conf-lab/lab-stream.log` from Lab or `conf/lab-stream.log` from Main before starting the next logged stream. Do not share the entire configuration directory.
4. Change one option at a time. Try the keyframe limit first if the picture freezes after gaps, or the decoder refresh setting if the problem follows a resolution or HDR transition.

Logging is local and opt-in. The log contains numeric diagnostics with relative timestamps. It excludes video, audio, device addresses, names and credentials. Turning logging off leaves the existing file alone. A new session starts a fresh file on the first complete sample. Automatic retries and Auto Test rounds in that session append to the same file. At the 1 MiB limit the worker copies roughly the newest half to a private temporary file, then replaces the log. This takes about 512 KiB of temporary space. Long stalls delay the next sample. The final incomplete window is omitted.

The video thread queues up to 16 samples. The session worker flushes on the first sample, every five buffered samples, on bitrate alerts, gaps or decoder pauses recorded by Bitrate history, and at normal shutdown. A crash can lose unflushed samples. Queue overflow skips log samples without waiting. A failed write stops logging for that connection and the summary warns that the log is incomplete.

- `ML_SAMPLE_V1` groups the following records by connection number, mode (0 Direct, 1 Queued, 2 Adaptive, 3 Low delay, 4 Smooth, 5 Rust Standard, 6 Rust Low Delay, 7 Rust Adaptive, 8 Rust Recovery), sequence and elapsed milliseconds. Elapsed time restarts per connection. The cumulative `skipped` counter counts missing log samples. `ML_END_V1` records totals for the connection including samples since rotated out.
- `ML_RUST_V1` requires **Moonlight Lab → Engines → Log Rust queue and recovery details** and either **Stream logging** or **Bitrate history**. `assembly_max_us` is the longest time from first packet to completed frame in the sampling window. The other fields are cumulative per connection. Compare successive samples to find increases in full queues, video skips, audio queue overflows, keyframe requests, video packets, sequence gaps, late or repeated packets, and repaired data shards. A late packet can fill a previous sequence gap. Sequence gaps alone do not establish permanent loss.
- `ML_RUST_V2` uses interval counts, including separate loss, decoder, queue and watchdog keyframe requests. When several reasons merge into one packet the first in that order gets credit. The upstream queue capacity is 2, 1, 3 or 4 events in Standard, Low Delay, Adaptive or Recovery. Its peak includes a pending send. The decoder job queue is separate. In Recovery an oldest frame age of 55 ms with at least two pending frames can trigger early recovery while synchronised.
- `ML_MEDIA_V1` includes the format masks used for negotiation, the selected format, RTP video bytes processed and compressed video bytes handed to the player. Their difference can include headers, FEC, discarded frames and sampling boundaries. It is not a complete network overhead measurement. It also includes cumulative IDR counts. A negative key acceptance time means there was no matched request and accepted keyframe in this interval. Common C tracks its instrumented loss retry site and reports no upstream Rust assembly age.
- `ML_DIAG_V1` reports the pressure classification, recovery time, audio queue peak, audio callback P95 in 500 microsecond bins capped at 16 ms, maximum callback duration and trim count. When audio_valid is 1, av_submit_delta_ms estimates submitted audio duration minus submitted video frame count divided by target FPS for that sample. This estimates delivery imbalance only. It cannot measure audiovisual sync on the display. No audio or video content is stored.
- `ML_DROP_V1` flags a fall of at least 30% between two consecutive measured windows when the first was at least 2 Mbps. For example, 24 to 16.8 Mbps qualifies. Warm-up and skipped windows break the comparison. This is a diagnostic threshold. A quiet scene alone can lower bitrate.
- `ML_SENSOR_V1` records thermal zone 0 in degrees Celsius and CPU 0 frequency in MHz where accessible. Missing values use -1. These and the process figures are the most recent worker readings, so they may lag the video by a sample or more. Zone 0 may monitor another component. Correlation with a drop cannot establish thermal throttling.

- `ML_VIDEO_V1` reports compressed video Mbps as bytes × 0.008 / elapsed milliseconds. For example, 3,000,000 bytes over 1,000 ms gives 24 Mbps. This excludes audio and transport overhead. Gaps can include frames withheld during recovery. A gap by itself cannot identify a Wi-Fi problem. `loss_idr` counts requests at the retry site. `decoder_idr` counts refreshes on resume or explicit decoder request.
- `ML_PROCESS_V1` reports process CPU time divided by elapsed time and RSS in KiB. A negative number means no measurement, including CPU usage in the first window. These counters cannot establish temperature or thermal throttling.
- `ML_BENCH_V1` follows [upstream PR #640](https://github.com/mariotaku/moonlight-tv/pull/640) from [repparw at 0635307](https://github.com/repparw/moonlight-tv/tree/063530714eb5b39256e8a3ba2b3815670332d2f2). The parser and tests in `tools/benchmark` are adapted from that revision. Lab selects telemetry at runtime. V1 counts decoder input units including repeats for consistency with the original parser. The optional unique-frame filter applies to the overlay. Decoder submissions can differ from actual panel refreshes. Decoder latency of -1 means unavailable. The V1 host average divides by all received units, while the overlay uses only valid latency reports.

For one connection with at least 20 benchmark windows, run the following from the project root. For a multi-connection log, pass the desired number as `summarize_run("lab-stream.log", run=2)` or `--run 2` in the comparison CLI. Warm-up windows are excluded. The parser refuses to combine multiple connections automatically.

```sh
python3 -c "import sys; sys.path.insert(0,'tools/benchmark'); from compare import summarize_run; print(summarize_run('lab-stream.log'))"
```

For matched runs from two different commits, use `python3 tools/benchmark/compare.py --help`. Keep the actual commit IDs. The comparison tool expects five logs per revision by default.

## Offline screen

The launcher reserves the sidebar's full travel distance when sizing the host card. The explanation wraps inside a scrollable text area and the actions keep a separate row. Select a known offline host with the sidebar open, then move focus to the actions. Verify both buttons remain visible. Selecting **Wake** sends a Wake-on-LAN packet. **Retry** asks the client to check the host again. Checking the layout requires neither action.

## Build and verify

Use a Linux webOS ARM Buildroot SDK, CMake, gettext and `ares-package` with ARM support. The Lab package was built in Release mode with GCC 12.2.0 and CMake 3.28.3. Point `TOOLCHAIN_FILE` at the SDK's `share/buildroot/toolchainfile.cmake`. Keep `MOONLIGHT_LIMIT_IDR_RETRIES` enabled at compile time so the runtime switch is available.

The build commands below without an archive create a C-only client. To enable Dual Core, prepare the pinned [moonlight-common-rust source](https://github.com/MrCreativ3001/moonlight-common-rust/tree/daa629f05f7e29e195179e0dd43002ce04907af0) in a clean checkout. Use Python 3.12 or later and a Rust toolchain with the ARMv7 Linux soft-float ABI target. The reference build used rustc 1.101.0. Set `TOOLCHAIN_DIR` to the relocated ARM webOS SDK. The preparation script verifies the SHA-256 of the source, then applies the port, frame lifetime, timing and counter fixes. It refuses to overwrite a prepared tree.

```sh
git submodule update --init --recursive
rev=daa629f05f7e29e195179e0dd43002ce04907af0
curl -fL "https://codeload.github.com/MrCreativ3001/moonlight-common-rust/tar.gz/$rev" -o "moonlight-rust-$rev.tar.gz"
python3.12 rust-core/prepare.py "moonlight-rust-$rev.tar.gz"
rustup target add armv7-unknown-linux-gnueabi
export CARGO_TARGET_ARMV7_UNKNOWN_LINUX_GNUEABI_LINKER="$TOOLCHAIN_DIR/bin/arm-webos-linux-gnueabi-gcc"
export TOOLCHAIN_FILE="$TOOLCHAIN_DIR/share/buildroot/toolchainfile.cmake"
export CARGO_TARGET_DIR="$PWD/rust-core/target"
cargo test --manifest-path rust-core/Cargo.toml --lib --release --locked
cargo build --manifest-path rust-core/Cargo.toml --release --locked --target armv7-unknown-linux-gnueabi
archive="$CARGO_TARGET_DIR/armv7-unknown-linux-gnueabi/release/libmoonlight_lab_dual.a"
CMAKE_BINARY_DIR=build/webos-dual ./scripts/webos/easy_build.sh -DCMAKE_BUILD_TYPE=Release -DMOONLIGHT_LIMIT_IDR_RETRIES=ON -DMOONLIGHT_LAB_IN_PLACE=ON -DMOONLIGHT_RUST_ARCHIVE="$archive"
```

The last command builds the in-place package. Set `MOONLIGHT_LAB_IN_PLACE=OFF` for a separate app. The linked executable supports `--lab-core-check` with the package libraries on the search path. It checks the C and Rust structure sizes and runs all nine offline cases before reading any settings. The Rust integration test connects to a synthetic loopback host, exercises rejection and reconnection, negotiates non-default ports and receives synthetic video and audio. It does not launch a PC game or test hardware playback.

### Common C only

```sh
git submodule update --init --recursive
./scripts/webos/easy_build.sh -DCMAKE_BUILD_TYPE=Release -DMOONLIGHT_LIMIT_IDR_RETRIES=ON -DMOONLIGHT_LAB_IN_PLACE=OFF
```

For a separate app, explicitly pass `-DMOONLIGHT_LAB_IN_PLACE=OFF` when reusing an existing build directory. The standalone output is `dist/local.moonlight.lab_3.8.1_arm.ipk`. Only if you want to replace the original client, build in another directory with the following command.

```sh
CMAKE_BINARY_DIR=build/webos-lab-main ./scripts/webos/easy_build.sh -DCMAKE_BUILD_TYPE=Release -DMOONLIGHT_LIMIT_IDR_RETRIES=ON -DMOONLIGHT_LAB_IN_PLACE=ON
```

The in-place package is `dist/com.limelight.webos_3.8.1_arm.ipk`. Verify app identity before installing. Use the following host tests from the repository root.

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

The paired PC, launch and resume requests, configuration and application lifecycle stay with the existing C client. Each new session uses one protocol core. For modes 5 through 8 the native Rust core owns RTSP, UDP video and audio, ENet control, packet reconstruction and input. The C adapter passes completed units to SS4S. SDL and LVGL still handle the UI. Rust sessions do not reuse Common C HDR metadata. Verify codec support, HDR, physical controller behavior and audio on the target host and TV.

[Hotaru #54](https://github.com/renjfk/hotaru-webos/pull/54) is a PlayStation Remote Play migration and provided a design reference for separating the session layers. [Moonlight Web Stream](https://github.com/MrCreativ3001/moonlight-web-stream) requires a separate service and is not linked.
