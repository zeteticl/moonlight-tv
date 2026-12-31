//! Local synthetic workload. No network, game data, host input or decoder.
//! Use the same protocol packetizer/depacketizer as the live Rust engine.
use moonlight_common::{
    proto::stream::{
        runtime::{Receive, UdpStream},
        video::{
            depayloader::VideoDepayloaderConfig,
            payloader::{VideoPayloader, VideoPayloaderConfig, VideoPayloaderFecConfig},
            stream::{VideoStream, VideoStreamConfig, VideoStreamEvent},
        },
    },
    types::{
        Instant,
        server::ServerVersion,
        video::{ServerFrameType, VideoFormat},
    },
};
use std::{
    net::{Ipv4Addr, SocketAddr},
    time::Duration,
};

pub fn trace(
    case: u32,
    frames: u32,
    mut received: impl FnMut(moonlight_common::types::video::frame::VideoFrame),
) -> Option<[u32; 4]> {
    let addr = SocketAddr::from((Ipv4Addr::LOCALHOST, 47998));
    let version = ServerVersion::new(7, 1, 431, -1);
    let mut now = Instant::ZERO;
    let mut source = VideoPayloader::new_unencrypted(VideoPayloaderConfig {
        server_version: version,
        packet_size: 1024,
        max_data_shards_per_block: 100,
        fec: Some(VideoPayloaderFecConfig {
            min_required_fec_packets: 1,
            fec_percentage: 25,
        }),
        encryption: None,
    });
    let mut rx = VideoStream::new_unencrypted(
        now,
        VideoStreamConfig {
            addr,
            queue: VideoDepayloaderConfig {
                packet_size: 1024,
                format: VideoFormat::Av1Main8,
                server_version: version,
                encryption: None,
            },
            fps: 60,
            sunshine_ping: None,
        },
    );
    let (mut packets, mut missing, mut complete, mut requests) = (0u32, 0u32, 0u32, 0u32);
    let mut request = false;
    for i in 0..frames {
        let key = i % 30 == 0 || request;
        request = false;
        source
            .push_frame(
                i * 1500,
                None,
                if key {
                    ServerFrameType::Idr
                } else {
                    ServerFrameType::PFrame
                },
                &[0x55; 3400],
            )
            .ok()?;
        let mut frame = Vec::with_capacity(6);
        while let Some(p) = source.poll_packet() {
            frame.push(p);
        }
        #[cfg(test)]
        if case == 9 {
            // Keep the RTP sequence intact but clear the data flag on the
            // last parity packet. The receiver still gets every datagram.
            use moonlight_common::types::video::packet::{RtpVideoHeader, VideoHeader, VideoHeaderFlags};
            let parity = frame.last_mut().unwrap();
            let mut bytes = parity.to_vec();
            let header = &mut bytes[RtpVideoHeader::SIZE..][..VideoHeader::SIZE];
            let mut h = VideoHeader::deserialize((&*header).try_into().unwrap());
            h.flags = VideoHeaderFlags::empty();
            h.serialize(header.try_into().unwrap());
            *parity = bytes.into();
        }
        if case == 6 && i % 3 == 0 {
            frame.swap(0, 1);
        }
        let loss = match case {
            1 => 1,
            2 => 3,
            3 => 5,
            _ => 0,
        };
        let jitter = match case {
            4 => 5,
            5 => 20,
            _ => 0,
        };
        let timed = Instant::ZERO
            + Duration::from_micros(i as u64 * 16667 + (i % 2 * jitter * 1000) as u64);
        now = now.max(timed);
        rx.handle_timeout(now).ok()?;
        for data in frame {
            packets += 1;
            if (packets.wrapping_mul(37) % 100) < loss
                || (case == 7 && (36..39).contains(&i))
                || (case == 8 && (36..54).contains(&i))
            {
                missing += 1;
                continue;
            }
            now = now + Duration::from_micros(100);
            rx.handle_receive(
                now,
                Receive {
                    source: addr,
                    data: &data,
                },
            )
            .ok()?;
            while let Some(event) = rx.poll_event() {
                match event {
                    VideoStreamEvent::OnFrame(f) => {
                        complete += 1;
                        received(f);
                    }
                    VideoStreamEvent::SignalIdr => {
                        requests += 1;
                        request = true;
                    }
                }
            }
        }
    }
    Some([packets, missing, complete, requests])
}

/// # Safety
/// out must have space for four u32 counters. Executed on the replay worker.
#[unsafe(no_mangle)]
pub unsafe extern "C" fn ml_rs_replay(case: u32, out: *mut u32) -> i32 {
    if out.is_null() || case > 8 {
        return -1;
    }
    match std::panic::catch_unwind(|| trace(case, 120, |_| {})) {
        Ok(Some(values)) => {
            unsafe {
                std::ptr::copy_nonoverlapping(values.as_ptr(), out, 4);
            };
            0
        }
        _ => -1,
    }
}

/// Run the live Rust queues on the synthetic arrival timeline. Each sample
/// has a 3 ms feed cost with one 85 ms simulated decoder stall at frame 60.
/// Emit the identical timeline for the C scheduling function.
/// # Safety
/// out points to 4 counters, timeline to 120 pairs and rows to 4 triples.
#[unsafe(no_mangle)]
pub unsafe extern "C" fn ml_rs_compare(
    case: u32,
    out: *mut u32,
    timeline: *mut u32,
    rows: *mut u32,
) -> i32 {
    if case > 8 || out.is_null() || timeline.is_null() || rows.is_null() {
        return -1;
    }
    let result = std::panic::catch_unwind(|| {
        let mut times = [[0u32; 2]; 120];
        let mut len = 0;
        let summary = trace(case, 120, |f| {
            if len >= 120 {
                return;
            }
            times[len] = [
                f.timings.enqueue_time.as_micros() as u32,
                (f.parsed_frame_type == moonlight_common::types::video::FrameType::Idr) as u32,
            ];
            len += 1;
        })?;
        if len == 0 || len != summary[2] as usize {
            return None;
        }
        let mut stats = [[0u32; 3]; 4];
        for (m, row) in stats.iter_mut().enumerate() {
            let mut policy = crate::policy::Policy::new(5 + m as u32, 60);
            let mut free = 0u32;
            let mut previous = None;
            let mut need_key = false;
            for (i, &[arrival, k]) in times[..len].iter().enumerate() {
                let key = k != 0;
                if need_key && !key {
                    continue;
                }
                let wait = free.saturating_sub(arrival);
                let ahead = times[i + 1..len]
                    .iter()
                    .take_while(|x| x[0] <= free)
                    .count();
                if !key && (ahead >= policy.limit() || policy.stale(wait, key)) {
                    need_key = true;
                    row[2] += 1;
                    continue;
                }
                need_key = false;
                let delay = policy.delay(
                    previous.map(|t| arrival.saturating_sub(t)),
                    wait,
                    ahead as u32,
                );
                previous = Some(arrival);
                free = arrival + wait + delay + if i == 59 { 85000 } else { 3000 };
                row[0] += 1;
                row[1] += wait + delay;
            }
        }
        Some((summary, times, stats))
    });
    let Ok(Some((summary, times, stats))) = result else {
        return -1;
    };
    unsafe {
        std::ptr::copy_nonoverlapping(summary.as_ptr(), out, 4);
        std::ptr::copy_nonoverlapping(times.as_ptr().cast(), timeline, 240);
        std::ptr::copy_nonoverlapping(stats.as_ptr().cast(), rows, 12);
    }
    0
}
#[test]
fn identical_trace_different_policies() {
    for case in 0..9 {
        let mut summary = [0; 4];
        let mut times = [0; 240];
        let mut rows = [0; 12];
        assert_eq!(
            unsafe {
                ml_rs_compare(
                    case,
                    summary.as_mut_ptr(),
                    times.as_mut_ptr(),
                    rows.as_mut_ptr(),
                )
            },
            0
        );
        assert!(rows.chunks_exact(3).all(|r| r[0] > 0 && r[0] <= summary[2]));
        assert!(
            times
                .chunks_exact(2)
                .take(summary[2] as usize)
                .map(|x| x[0])
                .is_sorted()
        );
        if case == 0 {
            assert!(rows[3] < rows[9] && rows[5] > 0);
        }
    }
}

#[test]
fn recovery_and_timing() {
    let mut elapsed = 0;
    for case in 0..9 {
        let [n, d, f, idr] = trace(case, 120, |v| {
            assert!(v.timings.enqueue_time >= v.timings.receive_time);
            elapsed += (v.timings.enqueue_time - v.timings.receive_time).as_micros();
            assert_eq!(v.buffers.iter().map(|x| x.data.len()).sum::<usize>(), 3400);
        })
        .unwrap();
        assert!(n >= 480 && f > 0);
        if case <= 6 {
            assert_eq!(f, 120, "case {case}");
        }
        if (1..=3).contains(&case) {
            assert!(d > 0);
        }
        if case >= 7 {
            assert!(idr > 0 && f < 120 && f >= 60);
        }
    }
    assert!(elapsed > 0);
}
#[test]
fn long_session() {
    let [_, _, n, _] = trace(0, 3600, |_| {}).unwrap();
    assert_eq!(n, 3600);
}
