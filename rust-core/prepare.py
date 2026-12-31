"""Prepare the pinned upstream for an offline build. Requires Python 3.12+."""
from pathlib import Path
import hashlib
import sys
import tarfile
import tempfile

REV = "daa629f05f7e29e195179e0dd43002ce04907af0"
SHA = "407162392d3d573ddc951ef188805e2c001a3ae47472b8f4760f098da8c9680e"
ROOT = Path(__file__).resolve().parent


def change(path, old, new):
    text = path.read_text(encoding="utf-8")
    if text.count(old) != 1:
        raise ValueError(f"Upstream layout changed in {path.name}")
    path.write_text(text.replace(old, new), encoding="utf-8", newline="\n")


def prepare(archive):
    if (ROOT / "upstream").exists():
        raise FileExistsError("Use a clean build tree. Existing upstream left untouched.")
    with archive.open("rb") as f, tempfile.TemporaryDirectory(dir=ROOT) as tmp:
        if hashlib.file_digest(f, "sha256").hexdigest() != SHA:
            raise ValueError("Expected the codeload tar.gz for " + REV)
        f.seek(0)
        with tarfile.open(fileobj=f) as tar:
            tar.extractall(tmp, filter="data")
        tree = Path(tmp) / ("moonlight-common-rust-" + REV)
        video = tree / "crates/proto/src/stream/video"
        stream = video / "stream.rs"
        depay = video / "depayloader.rs"
        # Offline replay generates its own FEC. Its repair packets must carry
        # the same RTP timestamp as the data shards, even after reordering.
        change(video / "payloader.rs", "                    timestamp: 0,",
               "                    timestamp,")
        # A single TV session owns this instrumentation. Counting happens only
        # after the upstream packet checks. No packet payloads are retained.
        (video / "lab.rs").write_bytes((ROOT / "lab_counters.rs").read_bytes())
        change(video / "mod.rs", "pub mod stream;", "pub mod stream;\npub mod lab;")
        # Count valid RTP arrivals before the depayloader filters packets by
        # video flags. Filtered packets still use an RTP sequence number.
        flag_check = "        if !video_header\n            .flags\n            .contains(VideoHeaderFlags::CONTAINS_VIDEO_DATA)"
        change(depay, flag_check,
               "        super::lab::packet(rtp_header.sequence_number, unencrypted_packet.len());\n"
               + flag_check)
        anchor = ".reconstruct_data(&mut shards[0..(total_data_shards + total_parity_shards)])?;"
        change(depay, anchor, anchor + "\n            super::lab::repair(total_data_shards - data_shards);")
        # Avoid reparsing every completed frame just to trace it. take_frame
        # below is authoritative and can signal malformed input without panic.
        change(depay, '''            // parse the frame mainly to log information
            let frame = self
                .frame(frame_index)
                .expect("failed to get frame after having successfully produced it");

            trace!(metadata = ?frame.metadata, parsed_ty = ?frame.parsed_frame_type, "produced frame");''',
               '            trace!(?frame_index, "produced frame");')
        change(stream, "        if let Some(current_frame) = self.current_frame {", '''
        // The upstream first-seen map otherwise grows for the entire stream.
        // Drop stale data while waiting for a replacement IDR as well.
        self.frames_first_seen.retain(|index, first| {
            if now >= *first + Duration::from_millis(250) {
                self.depayloader.discard_frame(*index);
                return false;
            }
            self.depayloader.is_frame_known(*index)
        });
        while self.frames_first_seen.len() > 32 {
            let Some((&old, _)) = self.frames_first_seen.iter().min_by_key(|(_, when)| **when)
                else { break; };
            self.frames_first_seen.remove(&old);
            self.depayloader.discard_frame(old);
        }
        if let Some(current_frame) = self.current_frame {''')
        change(stream, "self.depayloader.discard_frame(*known_frame);",
               "self.depayloader.discard_frame(*known_frame);\n"
               "                        self.frames_first_seen.remove(known_frame);")
        change(stream, '''            self.current_frame = Some(FrameIndex(frame_index.0 + 1));

            let frame = self
                .depayloader
                .take_frame(frame_index)
                .expect("VideoStream::update, take_frame");''',
               '''            self.current_frame = Some(FrameIndex(frame_index.0.wrapping_add(1)));
            let first = self.frames_first_seen.remove(&frame_index).unwrap_or(now);
            let Some(mut frame) = self.depayloader.take_frame(frame_index) else {
                self.current_frame = None;
                self.idr_deadline = now;
                return self.do_idr_request();
            };
            frame.timings.receive_time = first - Instant::ZERO;
            frame.timings.enqueue_time = now - Instant::ZERO;''')
        # RTSP uses semicolon-separated Transport parameters. Preserve the
        # colon variant and accept a port range as well as a single port.
        rtsp = tree / "crates/types/src/rtsp/messages/mod.rs"
        change(rtsp, 'key == "Transport"', 'key.eq_ignore_ascii_case("Transport")')
        change(rtsp, "attributes.split(':')", "attributes.split([';', ':'])")
        change(rtsp, "port = match value.parse::<u16>()",
               "let value = value.split_once('-').map_or(value, |p| p.0).trim();\n"
               "                    port = match value.parse::<u16>()")
        setup = tree / "crates/proto/src/stream/mod.rs"
        change(setup, "control_setup.port.unwrap_or(DEFAULT_VIDEO_PORT)",
               "control_setup.port.unwrap_or(moonlight_common_internal::ports::DEFAULT_CONTROL_PORT)")
        server = tree / "crates/types/src/sdp/server.rs"
        change(server, 'attribute.key == "sprop-parameter-sets=AAAAAU"',
               'attribute.key.contains("sprop-parameter-sets=AAAAAU") || attribute.value.as_deref().is_some_and(|v| v.contains("sprop-parameter-sets=AAAAAU"))')
        change(setup, "fn select_video_format(", "pub fn select_video_format(")
        change(setup, "if client.intersects(VideoFormats::MASK_AV1)",
               "if server.intersects(ServerCodecModeSupport::AV1_MAIN8 | ServerCodecModeSupport::AV1_MAIN10) && client.intersects(VideoFormats::MASK_AV1)")
        change(setup, "} else if server.intersects(ServerCodecModeSupport::MASK_HEVC)",
               "} else if server_sdp_video_formats.intersects(VideoFormats::MASK_H265) && server.intersects(ServerCodecModeSupport::MASK_HEVC)")
        change(setup, "            StreamingConfig::Local,\n            self.server_version,",
               "            self.client_settings.streaming_remotely,\n            self.server_version,")
        change(setup, "        Ok((client_sdp, opus_config, negotiated_video_format))",
               """        let mut client_sdp = client_sdp;
        let rate = video::lab::budget(self.client_settings.bitrate,
            self.client_settings.streaming_remotely == StreamingConfig::Remote);
        client_sdp.initial_bitrate_kbps = Some(rate);
        client_sdp.initial_peak_bitrate_kbps = Some(rate);
        client_sdp.vqos_minium_bitrate_kbps = Some(rate);
        client_sdp.vqos_maximum_bitrate_kbps = Some(rate);
        if video::lab::fixed() { client_sdp.sunshine_configured_bitrate_kbps = None; }
        Ok((client_sdp, opus_config, negotiated_video_format))""")
        driver = tree / "crates/tokio/src/stream/driver.rs"
        change(driver, "mpsc::channel(20)", "mpsc::channel(if name == \"video\" { moonlight_common_proto::stream::video::lab::capacity() } else { 20 })")
        change(stream, "self.events.push_back(VideoStreamEvent::OnFrame(frame));",
               "super::lab::assembled(frame_index.0);\n            self.events.push_back(VideoStreamEvent::OnFrame(frame));")
        change(stream, "        self.do_idr_request()?;", """        if super::lab::pending(self.current_frame.is_some(), self.frames_first_seen.len(),
                 self.frames_first_seen.values().min().map_or(0, |t| (now - *t).as_millis() as u32))
        { self.idr_deadline = now; }
        self.do_idr_request()?;""")
        tree.rename(ROOT / "upstream")


if __name__ == "__main__":
    prepare(Path(sys.argv[1]))
