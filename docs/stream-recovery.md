# Stream recovery on webOS

This experimental branch addresses the repeated keyframe requests described in
[issue #639](https://github.com/mariotaku/moonlight-tv/issues/639). It also corrects
two independent measurements in the performance overlay.

## Recovery during burst loss

When a gap is followed by a complete frame, Moonlight may need a new keyframe
(IDR) before it can display anything. The first such request goes out immediately.
If further gaps occur during the same wait, the client keeps one pending retry.
It sends that retry on the next complete frame at least 200 ms after the previous
request. A recovered picture or a new session clears the pending retry. The
receive thread never sleeps.

This can delay a second request by up to 200 ms plus the wait for a complete
frame. The existing emergency drop-limit, decoder refresh and reference frame
invalidation paths remain independent. No extra decoder capability is advertised.
After a temporary decoder pause, an accepted IDR satisfies the resume request.

The CMake option `MOONLIGHT_LIMIT_IDR_RETRIES` defaults to ON for webOS and OFF
elsewhere. Use `-DMOONLIGHT_LIMIT_IDR_RETRIES=OFF` to compare the original
network retry behavior. The setting controls the packet loss path only.
CMake generates the modified depacketizer in the build directory. It leaves
the pinned submodule untouched and checks each replacement site.

## Reading the overlay

- **Video frame gaps** measures skipped frame numbers divided by the sum of
  advancing frames and skipped numbers in the reporting window. For example,
  100, 101, 101, 103 gives one gap out of four, or 25%. Duplicate and older
  numbers cannot rewind the count. Frames withheld while waiting for an IDR
  can also create gaps. This percentage cannot identify Wi-Fi packet loss
  by itself and does not control the bitrate.
- **Host processing latency** averages the valid host samples in that window.
  A reported zero indicates a missing measurement. For 3 ms, no reading and
  5 ms, the overlay shows 4 ms even if the decoder was temporarily busy.
- **Decoder latency** remains unavailable when no decoder sample is available.

## Reproduce the offline test

Run these commands from the repository root with Git, CMake 3.19 or newer and a C11 compiler.

```sh
git submodule update --init core/moonlight-common-c
git -C core/moonlight-common-c submodule update --init enet
cmake -S tests/app/stream/recovery -B build/recovery
cmake --build build/recovery
ctest --test-dir build/recovery -V
```

Both tests use the pinned depacketizer and synthetic one-packet HEVC frames.
The clock, network requests, queue and decoder callbacks are simulated. At
60 fps with alternating frames missing for one second, the unmodified loss
path calls the request function 30 times and the limited path calls it 5 times.
The replay also checks a pending retry, immediate recovery, a second independent
loss and a fresh session. These are request counts before the network sender
can combine events. They do not predict visible FPS or delivered bitrate.

## TV comparison

Keep the host, scene, Wi-Fi link, codec, frame rate, resolution and requested
bitrate fixed. Compare builds with the option off and on. Record time to recover
after a freeze, keyframe requests, frame gaps and host/decoder latency separately.
Test an HDR transition and a reconnect as well. Keep pairing files and raw logs
private. The offline test does not establish the cause of the spikes in
[issue #637](https://github.com/mariotaku/moonlight-tv/issues/637).
