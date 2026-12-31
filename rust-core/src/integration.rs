//! Runs on the build host and the TV. All control traffic is loopback only.
use super::*;
use std::{ffi::CString, io::Read, net::TcpListener};
static FRAMES: AtomicU32 = AtomicU32::new(0);
extern "C" fn setup(
    _: u32,
    _: u32,
    _: u32,
    _: u32,
    _: u32,
    _: u32,
    _: u32,
    _: u32,
    _: u32,
    _: *const u8,
) -> i32 {
    -304
}
extern "C" fn video(p: *const Picture) -> i32 {
    let pic = unsafe { &*p };
    if pic.count == 1 && pic.assembly > 0 && unsafe { (*pic.parts).len } == 3400 {
        FRAMES.fetch_add(1, Relaxed);
        return 0;
    }
    -1
}
extern "C" fn audio(_: *const u8, _: u32) {}
extern "C" fn feedback(_: u32, _: u32, _: u32, _: u32, _: u32) {}
extern "C" fn cancelled() -> i32 {
    0
}
fn callbacks() -> Sink {
    Sink {
        setup,
        video,
        audio,
        feedback,
        cancelled,
    }
}

#[test]
fn four_modes_reject_reconnect_stream_media_and_stop() {
    // Exercise the counters here so two tests never own the live statistics
    // concurrently. Replay on other threads leaves these counters alone.
    {
        use moonlight_common::proto::stream::video::lab;
        lab::reset(true);
        let [sent, lost, complete, _] = crate::replay::trace(9, 12, |_| {}).unwrap();
        assert_eq!((lost, complete), (0, 12));
        assert_eq!((lab::count(0), lab::count(1)), (sent, 0));
        lab::reset(false);
    }
    let sink = callbacks();
    for mode in 5..=8 {
        let listener = TcpListener::bind(("127.0.0.1", 0)).unwrap();
        listener.set_nonblocking(true).unwrap();
        let url = CString::new(format!("rtsp://{}", listener.local_addr().unwrap())).unwrap();
        let server = thread::spawn(move || {
            let t = Instant::now();
            while t.elapsed() < Duration::from_secs(3) {
                if let Ok((mut client, _)) = listener.accept() {
                    client
                        .set_read_timeout(Some(Duration::from_secs(2)))
                        .unwrap();
                    let mut b = [0; 256];
                    let n = client.read(&mut b).unwrap();
                    return b[..n].starts_with(b"OPTIONS ");
                }
                thread::sleep(Duration::from_millis(5));
            }
            false
        });
        let config = Launch {
            address: c"127.0.0.1".as_ptr(),
            version: c"7.1.431.-1".as_ptr(),
            gfe: c"3.23.0.74".as_ptr(),
            url: url.as_ptr(),
            key: [1; 16],
            iv: [0, 0, 1, 0],
            width: 1920,
            height: 1080,
            fps: 60,
            bitrate: 20000,
            packet_size: 1392,
            formats: VideoFormats::H264.bits(),
            codecs: ServerCodecModeSupport::H264.bits(),
            encryption: EncryptionFlags::AUDIO.bits(),
            remote: StreamingConfig::Auto as u32,
            space: ColorSpace::Rec709 as u32,
            range: ColorRange::Limited as u32,
            channels: 2,
            mask: 1,
            mode,
            audio_mode: 1,
            details: 1,
            limit_idr: 1,
            local_audio: 0,
            sops: 0,
            rate_mode: 0,
        };
        let rc = unsafe { ml_rs_start_v2(&config, &sink, 0) };
        ml_rs_stop();
        assert!(
            server.join().unwrap(),
            "no RTSP OPTIONS, mode {mode}, result {rc}"
        );
        assert_eq!(rc, -302);
        assert!(RUNNING.lock().unwrap().is_none());
        positive(config);
        let mut ok = true;
        let n = replay::trace(0, 25, |frame| {
            ok &= submit(
                Job {
                    frame,
                    queued: Instant::now(),
                    generation: 0,
                },
                sink,
                0,
            );
        })
        .unwrap();
        assert_eq!(n[2], 25);
        assert!(ok);
    }
    assert_eq!(FRAMES.load(Relaxed), 100);
}

static VIDEO: AtomicU32 = AtomicU32::new(0);
static AUDIO: AtomicU32 = AtomicU32::new(0);
extern "C" fn accept(
    fmt: u32,
    w: u32,
    h: u32,
    fps: u32,
    hz: u32,
    ch: u32,
    _: u32,
    _: u32,
    _: u32,
    _: *const u8,
) -> i32 {
    if (fmt, w, h, fps, hz, ch) == (VideoFormats::H264.bits(), 1920, 1080, 60, 48000, 2) {
        0
    } else {
        -304
    }
}
extern "C" fn receive(p: *const Picture) -> i32 {
    let info = unsafe { &*p };
    if info.key == 1 && info.count >= 1 {
        VIDEO.fetch_add(1, Relaxed);
    }
    0
}
extern "C" fn listen(p: *const u8, n: u32) {
    if n == 3 && unsafe { std::slice::from_raw_parts(p, 3) } == [0xf8, 0xff, 0xfe] {
        AUDIO.fetch_add(1, Relaxed);
    }
}
fn positive(mut config: Launch) {
    use moonlight_common::{
        proto::stream::{
            audio::payloader::{AudioPayloader, AudioPayloaderConfig},
            video::payloader::{VideoPayloader, VideoPayloaderConfig},
        },
        types::video::ServerFrameType,
    };
    use std::{io::Write, net::UdpSocket};
    let here = ("127.0.0.1", 0);
    let tcp = TcpListener::bind(here).unwrap();
    tcp.set_nonblocking(true).unwrap();
    let url = CString::new(format!("rtsp://{}", tcp.local_addr().unwrap())).unwrap();
    config.url = url.as_ptr();
    // The PC only advertises H.264 in DESCRIBE, although the TV and
    // cached server mask also allow HEVC.
    config.formats |= VideoFormats::H265.bits();
    config.codecs |= ServerCodecModeSupport::HEVC.bits();
    config.encryption = 0;
    // The synthetic host emits fixed-size 1392 + 16 byte datagrams.
    config.remote = StreamingConfig::Local as u32;
    let sink = Sink {
        setup: accept,
        video: receive,
        audio: listen,
        ..callbacks()
    };
    VIDEO.store(0, Relaxed);
    AUDIO.store(0, Relaxed);
    let (end, stop) = sync::channel();
    let server = thread::spawn(move || {
        let video = UdpSocket::bind(here).unwrap();
        let audio = UdpSocket::bind(here).unwrap();
        for sock in [&video, &audio] {
            sock.set_nonblocking(true).unwrap();
        }
        let ctrl = UdpSocket::bind(here).unwrap();
        let cp = ctrl.local_addr().unwrap().port();
        let mut host = rusty_enet::Host::new(ctrl, rusty_enet::HostSettings::default()).unwrap();
        let mut v = VideoPayloader::new_unencrypted(VideoPayloaderConfig {
            server_version: ServerVersion::new(7, 1, 431, -1),
            packet_size: 1408,
            max_data_shards_per_block: 100,
            fec: None,
            encryption: None,
        });
        let mut a = AudioPayloader::new_unencrypted(AudioPayloaderConfig {
            frame_len: 3,
            fec: false,
            encryption: None,
        });
        let start = Instant::now();
        let mut i = 0;
        let mut buf = [0; 4096];
        let (mut va, mut aa) = (None, None);
        let mut commands = Vec::new();
        let mut controls = 0;
        while start.elapsed() < Duration::from_secs(6) && stop.try_recv().is_err() {
            if let Ok((mut c, _)) = tcp.accept() {
                c.set_read_timeout(Some(Duration::from_secs(2))).unwrap();
                let mut data = Vec::new();
                let request = loop {
                    let n = c.read(&mut buf).unwrap();
                    assert!(n > 0 && data.len() < 65536);
                    data.extend_from_slice(&buf[..n]);
                    let r = String::from_utf8_lossy(&data);
                    if let Some((h, b)) = r.split_once("\r\n\r\n") {
                        let size = h
                            .to_lowercase()
                            .lines()
                            .find_map(|line| {
                                line.strip_prefix("content-length: ")
                                    .and_then(|s| s.parse::<usize>().ok())
                            })
                            .unwrap_or(0);
                        if b.len() >= size {
                            break h.to_owned();
                        }
                    }
                };
                let seq = request
                    .lines()
                    .find_map(|l| l.strip_prefix("CSeq: "))
                    .unwrap();
                let msg = request.lines().next().unwrap();
                commands.push(msg.to_owned());
                let port = if msg.contains("audio") {
                    audio.local_addr().unwrap().port()
                } else if msg.contains("video") {
                    video.local_addr().unwrap().port()
                } else {
                    cp
                };
                let body = if msg.starts_with("DESCRIBE") {
                    "a=fmtp:97 surround-params=21101\r\n"
                } else {
                    ""
                };
                if msg.starts_with("PLAY") {
                    continue;
                }
                write!(c,"RTSP/1.0 200 OK\r\nCSeq: {seq}\r\nSession: 1234;timeout=90\r\nTransport: unicast;server_port={port}-{port};mode=play\r\nContent-Length: {}\r\n\r\n{body}",body.len()).unwrap();
            }
            while let Some(e) = host.service().unwrap() {
                if let rusty_enet::Event::Receive { .. } = e {
                    controls += 1;
                }
            }
            if let Ok((_, p)) = video.recv_from(&mut buf) {
                va = Some(p);
            }
            if let Ok((_, p)) = audio.recv_from(&mut buf) {
                aa = Some(p);
            }
            if let (Some(vp), Some(ap)) = (va, aa) {
                if i % 3 == 0 {
                    let nal = [
                        0, 0, 0, 1, 0x67, 0x64, 0x01, 0x1f, 0, 0, 0, 1, 0x68, 0xee, 0x11, 0, 0, 0,
                        1, 0x65, 0x88, 0x84, 0x11,
                    ];
                    v.push_frame(i * 500, None, ServerFrameType::Idr, &nal)
                        .unwrap();
                    while let Some(b) = v.poll_packet() {
                        video.send_to(&b, vp).unwrap();
                    }
                }
                a.push_frame(Duration::from_millis(i as u64 * 5), &[0xf8, 0xff, 0xfe])
                    .unwrap();
                while let Some(b) = a.poll_packet() {
                    audio.send_to(&b, ap).unwrap();
                }
                i += 1;
            }
            thread::sleep(Duration::from_millis(5));
        }
        (commands, controls, i)
    });
    let result = unsafe { ml_rs_start_v2(&config, &sink, 1) };
    let start = Instant::now();
    if result == 0 {
        ml_rs_idr();
        while start.elapsed() < Duration::from_secs(2)
            && (VIDEO.load(Relaxed) < 3 || AUDIO.load(Relaxed) < 3)
        {
            thread::sleep(Duration::from_millis(10));
        }
    }
    ml_rs_stop();
    let _ = end.send(());
    let history = server.join().unwrap();
    let counts = (
        VIDEO.load(Relaxed),
        AUDIO.load(Relaxed),
        ml_rs_stat(10),
        ml_rs_stat(5),
    );
    assert_eq!(result, 0, "{history:?}");
    assert!(
        counts.0 >= 3 && counts.1 >= 3 && counts.2 >= 3 && history.1 > 0,
        "{history:?} counts={counts:?}"
    );
}

#[test]
fn negotiation_and_driver_backpressure() {
    use moonlight_common::proto::stream::select_video_format as select;
    use moonlight_common::types::video::VideoFormat as F;
    let host = ServerCodecModeSupport::H264
        | ServerCodecModeSupport::HEVC
        | ServerCodecModeSupport::HEVC_MAIN10
        | ServerCodecModeSupport::AV1_MAIN8;
    let tv = VideoFormats::H264
        | VideoFormats::H265
        | VideoFormats::H265_MAIN10
        | VideoFormats::AV1_MAIN8;
    assert_eq!(select(host, VideoFormats::H264, tv), F::H264);
    assert_eq!(select(host, VideoFormats::H265, tv), F::H265Main10);
    assert_eq!(
        select(host, VideoFormats::H265, tv - VideoFormats::H265_MAIN10),
        F::H265
    );
    assert_eq!(select(host, VideoFormats::AV1_MAIN8, tv), F::Av1Main8);
    assert_eq!(
        select(ServerCodecModeSupport::H264, VideoFormats::H265, tv),
        F::H264
    );
    transport::configure(6, 0);
    assert_eq!(transport::budget(20000, false), 16000);
    assert_eq!(transport::budget(20000, true), 15500);
    assert_eq!(transport::capacity(), 1);
    transport::assembled(11);
    thread::sleep(Duration::from_millis(40));
    let age = micros(transport::dequeue(11).unwrap().elapsed());
    assert!(Policy::new(6, 60).stale(age, false));
    assert!(!transport::pending(true, 3, 55));
    transport::configure(8, 2);
    assert_eq!(transport::budget(20000, false), 20000);
    assert!(transport::pending(true, 3, 55));
    assert!(!transport::pending(true, 3, 54));
}
