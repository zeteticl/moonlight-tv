//! Native GameStream client. C owns pairing, launch and SS4S. Rust owns
//! RTSP, UDP media, error recovery and the control connection.
mod input;
#[cfg(test)]
mod integration;
mod policy;
mod replay;

use moonlight_common::proto::stream::video::lab as transport;
use moonlight_common::{
    crypto::rustcrypto::NO_TLS_CRYPTO_PROVIDER,
    proto::stream::{
        audio::stream::AudioStreamEvent as Audio, control::stream::ControlStreamEvent as Control,
        video::stream::VideoStreamEvent as Video,
    },
    tokio::{MoonlightStream, MoonlightStreamEvent as Event},
    types::{
        audio::AudioConfig,
        connection::{
            EncryptionFlags, MoonlightStreamConfig as Config, MoonlightStreamSettings as Settings,
            StreamingConfig,
        },
        control::{ActiveGamepads, packet::ControlPacket as Packet},
        encryption::{AesIv, AesKey, SunshineEncryption},
        server::ServerVersion,
        video::{
            ColorRange, ColorSpace, FrameType, ServerCodecModeSupport, VideoCapabilities,
            VideoFormats, frame::VideoFrame,
        },
    },
};
use num_traits::FromPrimitive;
use policy::Policy;
use std::{
    ffi::{CStr, c_char},
    panic::{AssertUnwindSafe, catch_unwind},
    sync::{
        Mutex,
        atomic::{AtomicBool, AtomicU32, Ordering::*},
        mpsc as sync,
    },
    thread,
    time::{Duration, Instant},
};
use tokio::{
    runtime::Builder,
    sync::mpsc,
    time::{interval, timeout},
};

#[repr(C)]
pub struct Launch {
    address: *const c_char,
    version: *const c_char,
    gfe: *const c_char,
    url: *const c_char,
    key: [u8; 16],
    iv: [u8; 4],
    width: u32,
    height: u32,
    fps: u32,
    bitrate: u32,
    packet_size: u32,
    formats: u32,
    codecs: u32,
    encryption: u32,
    remote: u32,
    space: u32,
    range: u32,
    channels: u32,
    mask: u32,
    mode: u32,
    audio_mode: u32,
    details: u32,
    limit_idr: u32,
    local_audio: u32,
    sops: u32,
    rate_mode: u32,
}
#[repr(C)]
pub struct Part {
    data: *const u8,
    len: u32,
    kind: u32,
}
#[repr(C)]
pub struct Picture {
    index: u32,
    key: u32,
    latency: u32,
    assembly: u32,
    wait: u32,
    depth: u32,
    parts: *const Part,
    count: u32,
}
#[repr(C)]
#[derive(Clone, Copy)]
pub struct Sink {
    setup: extern "C" fn(u32, u32, u32, u32, u32, u32, u32, u32, u32, *const u8) -> i32,
    video: extern "C" fn(*const Picture) -> i32,
    audio: extern "C" fn(*const u8, u32),
    feedback: extern "C" fn(u32, u32, u32, u32, u32),
    cancelled: extern "C" fn() -> i32,
}
struct Session {
    timing_flags: u32,
    config: Config,
    settings: Settings,
    mode: u32,
    audio_mode: u32,
    rate_mode: u32,
    details: bool,
    limit_idr: bool,
}
impl Launch {
    // Safety: all strings point to live NUL-terminated buffers for this call.
    unsafe fn copy(&self) -> Option<Session> {
        let text = |p: *const c_char| {
            if p.is_null() {
                None
            } else {
                unsafe { CStr::from_ptr(p) }
                    .to_str()
                    .ok()
                    .map(str::to_owned)
            }
        };
        let version: ServerVersion = text(self.version)?.parse().ok()?;
        if !version.is_sunshine_like()
            || !(5..=8).contains(&self.mode)
            || self.fps == 0
            || self.fps > 240
            || self.width == 0
            || self.height == 0
            || self.packet_size < 256
            || self.packet_size > 65535
        {
            return None;
        }
        let config = Config {
            address: text(self.address)?,
            version,
            gfe_version: text(self.gfe),
            server_codec_mode_support: ServerCodecModeSupport::from_bits_retain(self.codecs),
            rtsp_session_url: text(self.url),
            encryption: SunshineEncryption {
                aes_key: AesKey(self.key),
                aes_iv: AesIv(u32::from_be_bytes(self.iv)),
            },
            apollo_permissions: None,
            foundation_enable_mic: false,
        };
        let formats = VideoFormats::from_bits_truncate(self.formats);
        let mut settings = Settings {
            width: self.width,
            height: self.height,
            fps: self.fps,
            fps_x100: self.fps * 100,
            bitrate: self.bitrate,
            packet_size: self.packet_size,
            encryption_flags: EncryptionFlags::from_bits_retain(self.encryption),
            streaming_remotely: StreamingConfig::from_u32(self.remote)?,
            sops: self.sops != 0,
            hdr: formats.intersects(VideoFormats::H265_MAIN10 | VideoFormats::AV1_MAIN10),
            supported_video_formats: formats,
            color_space: ColorSpace::from_u32(self.space)?,
            color_range: ColorRange::from_u32(self.range)?,
            local_audio_play_mode: self.local_audio != 0,
            audio_config: match self.channels {
                2 => AudioConfig::STEREO,
                6 => AudioConfig::SURROUND_51,
                8 => AudioConfig::SURROUND_71,
                _ => return None,
            },
            gamepads_attached: ActiveGamepads::from_bits_retain(self.mask as u16),
            gamepads_persist_after_disconnect: false,
            enable_mic: false,
        };
        settings
            .adjust_for_server(
                config.version,
                config.gfe_version.as_deref().unwrap_or(""),
                config.server_codec_mode_support,
            )
            .ok()?;
        Some(Session {
            timing_flags: 0,
            config,
            settings,
            mode: self.mode,
            audio_mode: self.audio_mode,
            rate_mode: self.rate_mode,
            details: self.details != 0,
            limit_idr: self.limit_idr != 0,
        })
    }
}

struct Running {
    tx: mpsc::Sender<input::Command>,
    worker: thread::JoinHandle<()>,
}
static RUNNING: Mutex<Option<Running>> = Mutex::new(None);
static STOP: AtomicBool = AtomicBool::new(false);
static REFRESH: AtomicBool = AtomicBool::new(false);
static RTT: AtomicU32 = AtomicU32::new(0);
static VAR: AtomicU32 = AtomicU32::new(0);
static FEATURES: AtomicU32 = AtomicU32::new(0);
// Read synchronously from the video sink. Keep the v2 picture ABI unchanged.
thread_local! {static FRAME_RTP: std::cell::Cell<u32> = const {std::cell::Cell::new(0)};}
static DEPTH: AtomicU32 = AtomicU32::new(0);
static AUDIO_MS: AtomicU32 = AtomicU32::new(0);
static DRIVER_US: AtomicU32 = AtomicU32::new(0);
static REASONS: [AtomicU32; 4] = [const { AtomicU32::new(0) }; 4];
static PENDING_IDR: AtomicU32 = AtomicU32::new(0);
static RECOVERIES: AtomicU32 = AtomicU32::new(0);
static OVERFLOW: AtomicU32 = AtomicU32::new(0);
static SKIPPED: AtomicU32 = AtomicU32::new(0);
static AUDIO_LOST: AtomicU32 = AtomicU32::new(0);
static ASSEMBLY_MAX: AtomicU32 = AtomicU32::new(0);
static FAILED: AtomicBool = AtomicBool::new(false);
static GENERATION: AtomicU32 = AtomicU32::new(0);

#[unsafe(no_mangle)]
pub extern "C" fn ml_rs_stat(which: u32) -> u32 {
    match which {
        0 => RTT.load(Relaxed),
        1 => VAR.load(Relaxed),
        2 => FEATURES.load(Relaxed),
        3 => DEPTH.load(Relaxed),
        4 => AUDIO_MS.load(Relaxed),
        5 => RECOVERIES.load(Relaxed),
        6 => OVERFLOW.load(Relaxed),
        7 => SKIPPED.load(Relaxed),
        8 => AUDIO_LOST.load(Relaxed),
        9 => ASSEMBLY_MAX.swap(0, Relaxed),
        23 => transport::count(4),
        24 => transport::last_age(),
        25 => transport::key_delay(),
        26 => transport::take_packet_gap(),
        27 => FRAME_RTP.get(),
        14 => DRIVER_US.swap(0, Relaxed),
        15..=18 => transport::drain(which - 15),
        19..=22 => REASONS[(which - 19) as usize].load(Relaxed),
        10..=13 => moonlight_common::proto::stream::video::lab::count((which - 10) as usize),
        _ => 0,
    }
}
#[unsafe(no_mangle)]
pub extern "C" fn ml_rs_idr() {
    request(3);
}
fn request(reason: u32) {
    PENDING_IDR.fetch_or(1 << reason, AcqRel);
    REFRESH.store(true, Release);
}

struct Job {
    frame: VideoFrame,
    queued: Instant,
    generation: u32,
}
fn micros(d: Duration) -> u32 {
    d.as_micros().min(u32::MAX as u128) as u32
}

fn submit(job: Job, sink: Sink, depth: u32) -> bool {
    let f = job.frame;
    let mut parts = [const {
        Part {
            data: std::ptr::null(),
            len: 0,
            kind: 0,
        }
    }; 128];
    if f.buffers.is_empty() || f.buffers.len() > parts.len() {
        return false;
    }
    for (p, b) in parts.iter_mut().zip(&f.buffers) {
        *p = Part {
            data: b.data.as_ptr(),
            len: b.data.len() as u32,
            kind: b.buffer_type as u32,
        };
    }
    let assembly = micros(
        f.timings
            .enqueue_time
            .saturating_sub(f.timings.receive_time),
    );
    ASSEMBLY_MAX.fetch_max(assembly, Relaxed);
    let pic = Picture {
        index: f.metadata.frame_index.0,
        key: (f.parsed_frame_type == FrameType::Idr) as u32,
        latency: f
            .metadata
            .host_processing_latency
            .map_or(0, |d| micros(d) / 100),
        assembly,
        wait: micros(job.queued.elapsed()),
        depth,
        parts: parts.as_ptr(),
        count: f.buffers.len() as u32,
    };
    // The depayloader converts 90 kHz ticks to Duration. Recover the
    // nearest tick before crossing into the common timing collector.
    FRAME_RTP.set(((f.metadata.timestamp.as_nanos() * 9 + 50_000) / 100_000) as u32);
    (sink.video)(&pic) == 0
}

fn invalidate(reason: u32) {
    GENERATION.fetch_add(1, AcqRel);
    request(reason);
}
fn video_worker(rx: sync::Receiver<Job>, sink: Sink, mut policy: Policy) {
    let mut last = None;
    while let Ok(job) = rx.recv() {
        let depth = DEPTH.fetch_sub(1, AcqRel) - 1;
        if STOP.load(Acquire) {
            break;
        }
        if job.generation != GENERATION.load(Acquire) {
            SKIPPED.fetch_add(1, Relaxed);
            continue;
        }
        let key = job.frame.parsed_frame_type == FrameType::Idr;
        let age = micros(job.queued.elapsed());
        if policy.stale(age, key) {
            SKIPPED.fetch_add(1, Relaxed);
            invalidate(2);
            continue;
        }
        if key {
            policy.resume();
        }
        let delay = policy.delay(
            last.map(|t: Instant| micros(job.queued.saturating_duration_since(t))),
            age,
            depth,
        );
        last = Some(job.queued);
        if delay > 0 {
            thread::sleep(Duration::from_micros(delay as u64));
        }
        if job.generation != GENERATION.load(Acquire) {
            SKIPPED.fetch_add(1, Relaxed);
            continue;
        }
        let queued = job.queued;
        if !submit(job, sink, depth) {
            invalidate(1);
        }
        if policy.guarded() {
            policy.handoff(micros(queued.elapsed()));
        }
    }
}

fn feedback(p: Packet, sink: Sink) -> bool {
    match p {
        Packet::ServerTermination { .. } => return false,
        Packet::ControllerRumbleData {
            controller_number,
            low_frequency,
            high_frequency,
            ..
        } => (sink.feedback)(
            1,
            controller_number.into(),
            low_frequency.into(),
            high_frequency.into(),
            0,
        ),
        Packet::ControllerRumbleTriggers {
            controller_number,
            left_trigger_motor,
            right_trigger_motor,
        } => (sink.feedback)(
            2,
            controller_number.into(),
            left_trigger_motor.into(),
            right_trigger_motor.into(),
            0,
        ),
        Packet::ControllerSetMotion {
            controller_number,
            rate,
            motion_type,
        } => (sink.feedback)(
            3,
            controller_number.into(),
            motion_type as u32,
            rate.into(),
            0,
        ),
        Packet::ControllerSetLed {
            controller_number,
            r,
            g,
            b,
        } => (sink.feedback)(4, controller_number.into(), r.into(), g.into(), b.into()),
        Packet::HdrMode { enabled, .. } => (sink.feedback)(5, enabled as u32, 0, 0, 0),
        _ => {}
    }
    true
}

type ResultCode = Result<(), i32>;
async fn run(
    cfg: Session,
    sink: Sink,
    ready: &sync::SyncSender<i32>,
    mut input: mpsc::Receiver<input::Command>,
) -> ResultCode {
    moonlight_common::proto::stream::video::lab::reset(cfg.details);
    transport::configure(cfg.mode, cfg.rate_mode);
    let mut policy = Policy::new(cfg.mode, cfg.settings.fps);
    policy.set_guard(cfg.timing_flags & 1 != 0 && cfg.settings.fps == 60);
    policy.tune(cfg.timing_flags);
    let connecting = MoonlightStream::connect(
        cfg.config,
        cfg.settings,
        &NO_TLS_CRYPTO_PROVIDER,
        VideoCapabilities::default(),
    );
    tokio::pin!(connecting);
    let mut tick = interval(Duration::from_millis(20));
    tick.set_missed_tick_behavior(tokio::time::MissedTickBehavior::Skip);
    let began = Instant::now();
    let mut stream = loop {
        tokio::select! {
         result=&mut connecting=>break result.map_err(|_|-302)?,
         _=tick.tick()=>{
          if (sink.cancelled)()!=0 || began.elapsed()>Duration::from_secs(18){return Err(-303);}
         }
        }
    };
    let vs = stream.video_setup();
    let a = stream.audio_setup();
    if a.channel_count as usize > a.mapping.len()
        || a.channel_count == 0
        || a.sample_rate != 48000
        || a.samples_per_frame == 0
        || a.samples_per_frame > 5760
        || a.streams == 0
        || a.coupled_streams > a.streams
        || a.streams + a.coupled_streams != a.channel_count
    {
        return Err(-304);
    }
    let rc = (sink.setup)(
        vs.format as u32,
        vs.width,
        vs.height,
        vs.redraw_rate,
        a.sample_rate,
        a.channel_count,
        a.streams,
        a.coupled_streams,
        a.samples_per_frame,
        a.mapping.as_ptr(),
    );
    if rc != 0 {
        return Err(rc);
    }
    let features = stream.host_features();
    FEATURES.store(
        (features.touch as u32) | ((features.controller_touch as u32) << 1),
        Release,
    );
    let (vtx, vrx) = sync::sync_channel::<Job>(policy.limit());
    let (atx, arx) = sync::sync_channel::<Vec<u8>>(20);
    let frame_ms = (a.samples_per_frame * 1000 / a.sample_rate).max(1);
    let video = thread::Builder::new()
        .name("RustVideo".into())
        .spawn(move || video_worker(vrx, sink, policy))
        .map_err(|_| -305)?;
    let audio = thread::Builder::new()
        .name("RustAudio".into())
        .spawn(move || {
            while let Ok(data) = arx.recv() {
                AUDIO_MS.fetch_sub(frame_ms, AcqRel);
                if STOP.load(Acquire) {
                    break;
                }
                (sink.audio)(data.as_ptr(), data.len() as u32);
            }
        });
    let Ok(audio) = audio else {
        drop(vtx);
        let _ = video.join();
        return Err(-305);
    };
    let result = AssertUnwindSafe(async {
        ready.send(0).map_err(|_| -305)?;
        let waiting_since = Instant::now();
        let mut last_idr = None;
        let mut stats = Instant::now();
        let mut generation = GENERATION.load(Acquire);
        let mut waiting = true;
        let mut failure = false;
        let mut prev_index = None;
        while !STOP.load(Acquire) {
            if video.is_finished() || audio.is_finished() || FAILED.load(Acquire) {
                failure = true;
                break;
            }
            if REFRESH.load(Acquire)
                && last_idr.is_none_or(|t: Instant| {
                    t.elapsed() >= Duration::from_millis(policy.idr_ms(cfg.limit_idr))
                })
            {
                REFRESH.store(false, Release);
                if PENDING_IDR.load(Acquire) == 0 {
                    continue;
                }
                if stream.send_raw(Packet::RequestIdr).is_err() {
                    failure = true;
                    break;
                }
                let mask = PENDING_IDR.swap(0, AcqRel);
                if mask != 0 {
                    REASONS[mask.trailing_zeros() as usize].fetch_add(1, Relaxed);
                }
                transport::key_sent();
                RECOVERIES.fetch_add(1, Relaxed);
                last_idr = Some(Instant::now());
            }
            tokio::select! {
              _=tick.tick()=>{
                 if stats.elapsed()>=Duration::from_millis(250){
                   if let Ok(info)=stream.estimated_rtt(){
                     RTT.store(info.rtt.as_millis() as u32,Relaxed);
                     VAR.store(info.rtt_variance.as_millis() as u32,Relaxed);
                   }
                   stats=Instant::now();
                 }
                 // A silent start has no preceding IDR request to time a retry from.
                 if waiting && last_idr.unwrap_or(waiting_since).elapsed() >= Duration::from_millis(500) {
                     ml_rs_idr();
                 }
              }
              cmd=input.recv()=>{
                 let Some(cmd)=cmd else {break;};
                 if cmd.apply(&mut stream).is_err(){failure=true;break;}
              }
              event=stream.drive()=>match event{
                Ok(Event::Video(Video::SignalIdr))=>{request(0);}
                Ok(Event::Video(Video::OnFrame(frame)))=>{
                  let key=frame.parsed_frame_type==FrameType::Idr;
                  let index=frame.metadata.frame_index.0;
                  if policy.recovery() && !key && prev_index.is_some_and(|n:u32|n.wrapping_add(1)!=index){invalidate(0);}
                  prev_index=Some(index);
                  let current=GENERATION.load(Acquire);
                  if current!=generation{waiting=true;generation=current;}
                  if waiting && !key{SKIPPED.fetch_add(1,Relaxed);ml_rs_idr();continue;}
                  if key{waiting=false;REFRESH.store(false,Release);PENDING_IDR.store(0,Release);}
                  let queued=transport::dequeue(index).unwrap_or_else(Instant::now);
                  DRIVER_US.fetch_max(micros(queued.elapsed()),Relaxed);
                  let job=Job{frame,queued,generation};
                  DEPTH.fetch_add(1,AcqRel);
                  if vtx.try_send(job).is_err(){
                      DEPTH.fetch_sub(1,AcqRel);OVERFLOW.fetch_add(1,Relaxed);SKIPPED.fetch_add(1,Relaxed);
                      invalidate(2);
                  }
                }
                Ok(Event::Audio(Audio::OnFrame(f)))=>{
                   if cfg.audio_mode==0 {
                      (sink.audio)(f.buffer.as_ptr(),f.buffer.len() as u32);
                   }else{
                      AUDIO_MS.fetch_add(frame_ms,AcqRel);
                      if atx.try_send(f.buffer.to_vec()).is_err(){
                          AUDIO_MS.fetch_sub(frame_ms,AcqRel);AUDIO_LOST.fetch_add(1,Relaxed);
                      }
                   }
                }
                Ok(Event::Control(Control::Packet(p)))=>{if !feedback(p,sink){break;}}
                Ok(Event::Control(Control::Disconnect))|Err(_)=>{failure=true;break;}
                _=>{}
              }
            }
        }
        let _ = stream.disconnect();
        let _ = timeout(Duration::from_millis(120), async {
            while stream.is_alive() {
                if stream.drive().await.is_err() {
                    break;
                }
            }
        })
        .await;
        if failure { Err(-306) } else { Ok(()) }
    });
    // Scope the media workers even if a dependency panics.
    let joined = guard_future(result).await;
    drop(vtx);
    drop(atx);
    let video_ok = video.join().is_ok();
    let audio_ok = audio.join().is_ok();
    if !video_ok || !audio_ok {
        return Err(-307);
    }
    joined
}

async fn guard_future<F: std::future::Future<Output = ResultCode>>(
    f: AssertUnwindSafe<F>,
) -> ResultCode {
    use std::{future::Future, pin::pin};
    let mut f = pin!(f);
    std::future::poll_fn(|cx| {
        catch_unwind(AssertUnwindSafe(|| f.as_mut().poll(cx)))
            .unwrap_or(std::task::Poll::Ready(Err(-307)))
    })
    .await
}

/// # Safety
/// Arguments and strings remain valid until this returns. Sink functions
/// must remain callable until ml_rs_stop has joined all three workers.
#[unsafe(no_mangle)]
pub unsafe extern "C" fn ml_rs_start_v2(launch: *const Launch, sink: *const Sink, guard: u32) -> i32 {
    catch_unwind(AssertUnwindSafe(|| {
        if launch.is_null() || sink.is_null() {
            return -301;
        }
        let Some(mut session) = (unsafe { (*launch).copy() }) else {
            return -301;
        };
        session.timing_flags = guard;
        let sink = unsafe { *sink };
        let Ok(mut running) = RUNNING.lock() else {
            return -305;
        };
        if running.is_some() {
            return -305;
        }
        for value in [
            &RTT,
            &VAR,
            &FEATURES,
            &DEPTH,
            &AUDIO_MS,
            &RECOVERIES,
            &OVERFLOW,
            &SKIPPED,
            &AUDIO_LOST,
            &ASSEMBLY_MAX,
            &GENERATION,
        ] {
            value.store(0, Relaxed);
        }
        for r in &REASONS {
            r.store(0, Relaxed);
        }
        PENDING_IDR.store(0, Relaxed);
        DRIVER_US.store(0, Relaxed);
        for flag in [&STOP, &FAILED, &REFRESH] {
            flag.store(false, Release);
        }
        let (tx, rx) = mpsc::channel(256);
        let (notify, ready) = sync::sync_channel(0);
        let Ok(worker) = thread::Builder::new()
            .name("RustStream".into())
            .spawn(move || {
                let outcome = catch_unwind(AssertUnwindSafe(|| {
                    let rt = Builder::new_current_thread()
                        .enable_all()
                        .build()
                        .map_err(|_| -305)?;
                    rt.block_on(run(session, sink, &notify, rx))
                }))
                .unwrap_or(Err(-307));
                let rc = outcome.err().unwrap_or(0);
                if !STOP.load(Acquire) {
                    if notify.send(if rc == 0 { -306 } else { rc }).is_err() {
                        (sink.feedback)(0, (rc != 0) as u32, 0, 0, 0);
                    }
                }
            })
        else {
            return -305;
        };
        *running = Some(Running { tx, worker });
        drop(running);
        ready.recv().unwrap_or(-305)
    }))
    .unwrap_or(-307)
}
#[unsafe(no_mangle)]
pub extern "C" fn ml_rs_stop() {
    STOP.store(true, Release);
    let current = RUNNING.lock().ok().and_then(|mut r| r.take());
    if let Some(Running { tx, worker }) = current {
        drop(tx);
        let _ = worker.join();
    }
}

#[unsafe(no_mangle)]
pub extern "C" fn ml_rs_layout(
    launch: usize,
    part: usize,
    pic: usize,
    sink: usize,
    input: usize,
) -> i32 {
    let expected = [
        size_of::<Launch>(),
        size_of::<Part>(),
        size_of::<Picture>(),
        size_of::<Sink>(),
        size_of::<input::InputData>(),
    ];
    ([launch, part, pic, sink, input] != expected) as i32
}
