// C owns the paired host, /launch and the SS4S callbacks. The Rust core
// receives only a per-launch configuration. No pairing files cross the ABI.
#include "rust_engine.h"
#include "session_priv.h"
#include "connection/session_connection.h"
#include "video/session_video.h"
#include "audio/session_audio.h"
#include <stdatomic.h>
#include <string.h>
#include <limits.h>

typedef struct {
    const char *address, *version, *gfe, *url;
    uint8_t key[16], iv[4];
    uint32_t width, height, fps, bitrate, packet_size, formats, codecs;
    uint32_t encryption, remote, space, range, channels, mask, mode;
    uint32_t audio_mode, details, limit_idr, local_audio, sops, rate_mode;
} rs_launch_t;

typedef struct { const uint8_t *data; uint32_t len, kind; } rs_part_t;
typedef struct {
    uint32_t index, key, latency, assembly, wait, depth;
    const rs_part_t *parts;
    uint32_t count;
} rs_picture_t;
typedef struct {
    int (*setup)(uint32_t,uint32_t,uint32_t,uint32_t,uint32_t,uint32_t,uint32_t,uint32_t,uint32_t,const uint8_t *);
    int (*video)(const rs_picture_t *);
    void (*audio)(const uint8_t *,uint32_t);
    void (*feedback)(uint32_t,uint32_t,uint32_t,uint32_t,uint32_t);
    int (*cancelled)(void);
} rs_sink_t;
extern int ml_rs_start_v2(const rs_launch_t *, const rs_sink_t *, uint32_t);
extern void ml_rs_stop(void);
extern void ml_rs_idr(void);

static session_t *owner;
static CONNECTION_LISTENER_CALLBACKS *listener;
static atomic_bool routing;
static bool video_open, audio_open;
static _Thread_local unsigned submit_depth;

static int cancelled(void) {
    SDL_LockMutex(owner->mutex);
    bool stop = owner->interrupted;
    SDL_UnlockMutex(owner->mutex);
    return stop;
}
static int setup(uint32_t fmt, uint32_t w, uint32_t h, uint32_t fps, uint32_t hz, uint32_t channels,
                 uint32_t streams, uint32_t coupled, uint32_t samples, const uint8_t *map) {
    if (cancelled() || !w || w > 8192 || !h || h > 8192 || !fps || fps > 240 ||
        !(owner->config.stream.supportedVideoFormats & fmt)) return -304;
    if (!channels || channels > AUDIO_CONFIGURATION_MAX_CHANNEL_COUNT || !map) return -304;
    int rc = ss4s_dec_callbacks.setup(fmt,w,h,fps,owner,0);
    if (rc) return rc;
    video_open = true;
    OPUS_MULTISTREAM_CONFIGURATION opus = {
        .sampleRate=hz, .channelCount=channels, .streams=streams, .coupledStreams=coupled, .samplesPerFrame=samples
    };
    memcpy(opus.mapping,map,channels);
    rc = ss4s_aud_callbacks.init(owner->config.stream.audioConfiguration,&opus,owner,0);
    if (!rc) audio_open = true;
    return rc;
}

static int video(const rs_picture_t *p) {
    if (!p || !p->count || p->count > 128 || !p->parts) return DR_NEED_IDR;
    LENTRY entries[128];
    DECODE_UNIT du = {0};
    uint64_t now = LiGetMicroseconds();
    du.enqueueTimeUs = now > p->wait ? now-p->wait : 0;
    du.receiveTimeUs = du.enqueueTimeUs > p->assembly ? du.enqueueTimeUs-p->assembly : 0;
    du.frameNumber = (int)p->index;
    du.rtpTimestamp=ml_rs_stat(RS_FRAME_RTP);
    du.frameType = p->key ? FRAME_TYPE_IDR : FRAME_TYPE_PFRAME;
    du.frameHostProcessingLatency = p->latency > UINT16_MAX ? UINT16_MAX : p->latency;
    du.bufferList = entries;
    for (uint32_t i=0; i<p->count; ++i) {
        const rs_part_t *b = p->parts+i;
        if (!b->data || !b->len || b->len > 32u*1024*1024-(unsigned)du.fullLength) return DR_NEED_IDR;
        entries[i] = (LENTRY){.data=(char *)b->data,.length=(int)b->len,.bufferType=(int)b->kind,
                              .next=i+1<p->count ? entries+i+1 : NULL};
        du.fullLength += (int)b->len;
    }
    submit_depth=p->depth;
    int result=ss4s_dec_callbacks.submitDecodeUnit(&du);
    submit_depth=0;
    return result;
}
static void audio(const uint8_t *data,uint32_t len) {
    if (data && len <= INT_MAX) ss4s_aud_callbacks.decodeAndPlaySample((char *)data,(int)len);
}
static void feedback(uint32_t type,uint32_t a,uint32_t b,uint32_t c,uint32_t d) {
    switch(type) {
        case 0: listener->connectionTerminated(a ? -306 : ML_ERROR_GRACEFUL_TERMINATION); break;
        case 1: if (a<16) listener->rumble(a,b,c); break;
        case 2: if (a<16) listener->rumbleTriggers(a,b,c); break;
        case 3: if (a<16) listener->setMotionEventState(a,b,c); break;
        case 4: if (a<16) listener->setControllerLED(a,b,c,d); break;
        case 5: listener->setHdrMode(a!=0); break;
    }
}

void rust_stop(void) {
    ml_rs_stop(); // Join all media callbacks before closing SS4S.
    if (audio_open) ss4s_aud_callbacks.cleanup();
    if (video_open) ss4s_dec_callbacks.cleanup();
    video_open = audio_open = false;
    owner = NULL;
    listener = NULL;
    atomic_store(&routing,false);
}

int rust_start(session_t *s,int mask,CONNECTION_LISTENER_CALLBACKS *cb) {
    STREAM_CONFIGURATION *cfg=&s->config.stream;
    SERVER_INFORMATION *si=&s->server->serverInfo;
    rs_launch_t launch = {
        .address=si->address,.version=si->serverInfoAppVersion,.gfe=si->serverInfoGfeVersion,
        .url=si->rtspSessionUrl,.width=cfg->width,.height=cfg->height,.fps=cfg->fps,
        .bitrate=cfg->bitrate,.packet_size=cfg->packetSize,.formats=cfg->supportedVideoFormats,
        .codecs=si->serverCodecModeSupport,.encryption=cfg->encryptionFlags,.remote=cfg->streamingRemotely,
        .space=cfg->colorSpace,.range=cfg->colorRange,.channels=CHANNEL_COUNT_FROM_AUDIO_CONFIGURATION(cfg->audioConfiguration),
        .mask=mask,.mode=s->lab.engine,.details=s->lab.trace || s->lab.adaptive_rate || s->lab.bench || s->lab.history,
        .audio_mode=s->lab.audio_queue,.rate_mode=s->lab.rate_mode,.limit_idr=s->lab.idr_limit,
        .local_audio=s->config.local_audio,.sops=s->config.sops
    };
    memcpy(launch.key,cfg->remoteInputAesKey,sizeof(launch.key));
    memcpy(launch.iv,cfg->remoteInputAesIv,sizeof(launch.iv));
    const rs_sink_t sink={setup,video,audio,feedback,cancelled};
    owner=s;
    listener=cb;
    atomic_store(&routing,true);
    // Keep bit zero compatible with the original v2 guard argument.
    uint32_t flags=(s->lab.guard_60?1u:0u) | (!s->lab.pacing?2u:0u) |
                   (s->lab.jitter_buffer?4u:0u) | (s->lab.rust_drain?8u:0u) |
                   (s->lab.burst_pace?16u:0u);
    int result=ml_rs_start_v2(&launch,&sink,flags);
    volatile unsigned char *p=(volatile unsigned char *)&launch;
    for (size_t i=0;i<sizeof(launch);i++) p[i]=0;
    if (result) rust_stop();
    return result;
}

// Only the dual-core executable uses --wrap. Existing C sessions always
// pass through to the original implementation, with no Rust input copying.
typedef struct { uint32_t kind; int32_t fields[9]; float values[5]; } rs_input_t;
extern int ml_rs_input(const rs_input_t *);
extern int ml_rs_text(const uint8_t *,uint32_t);
#define ROUTE(name,params,args,...) \
    extern int __real_##name params; \
    int __wrap_##name params { \
        if (!atomic_load(&routing)) return __real_##name args; \
        return ml_rs_input(&(rs_input_t){__VA_ARGS__}); \
    }
ROUTE(LiSendMouseMoveEvent,(short x,short y),(x,y),1,{x,y},{0})
ROUTE(LiSendMousePositionEvent,(short x,short y,short w,short h),(x,y,w,h),2,{x,y,w,h},{0})
ROUTE(LiSendMouseButtonEvent,(char a,int b),(a,b),3,{a,b},{0})
ROUTE(LiSendKeyboardEvent,(short k,char a,char m),(k,a,m),4,{k,a,m},{0})
ROUTE(LiSendScrollEvent,(signed char n),(n),5,{120*n},{0})
ROUTE(LiSendHScrollEvent,(signed char n),(n),6,{120*n},{0})
ROUTE(LiSendHighResScrollEvent,(short n),(n),5,{n},{0})
ROUTE(LiSendHighResHScrollEvent,(short n),(n),6,{n},{0})
ROUTE(LiSendTouchEvent,(uint8_t a,uint32_t id,float x,float y,float p,float maj,float min,uint16_t rot),
      (a,id,x,y,p,maj,min,rot),7,{a,(int32_t)id,rot},{x,y,p,maj,min})
ROUTE(LiSendMultiControllerEvent,(short n,short m,int b,unsigned char l,unsigned char r,short lx,short ly,short rx,short ry),
      (n,m,b,l,r,lx,ly,rx,ry),8,{n,m,b,l,r,lx,ly,rx,ry},{0})
ROUTE(LiSendControllerArrivalEvent,(uint8_t n,uint16_t m,uint8_t t,uint32_t b,uint16_t c),
      (n,m,t,b,c),9,{n,m,t,(int32_t)b,c},{0})
ROUTE(LiSendControllerMotionEvent,(uint8_t n,uint8_t t,float x,float y,float z),(n,t,x,y,z),10,{n,t},{x,y,z})
ROUTE(LiSendControllerTouchEvent,(uint8_t n,uint8_t t,uint32_t id,float x,float y,float p),
      (n,t,id,x,y,p),11,{n,t,(int32_t)id},{x,y,p})
extern int __real_LiSendUtf8TextEvent(const char *,unsigned int);
int __wrap_LiSendUtf8TextEvent(const char *s,unsigned int n) {
    return atomic_load(&routing) ? ml_rs_text((const uint8_t *)s,n) : __real_LiSendUtf8TextEvent(s,n);
}
extern uint32_t __real_LiGetHostFeatureFlags(void);
uint32_t __wrap_LiGetHostFeatureFlags(void) {
    return atomic_load(&routing) ? ml_rs_stat(RS_FEATURES) : __real_LiGetHostFeatureFlags();
}
extern int __real_LiGetPendingAudioDuration(void);
int __wrap_LiGetPendingAudioDuration(void) {
    return atomic_load(&routing) ? (int)ml_rs_stat(RS_AUDIO_MS) : __real_LiGetPendingAudioDuration();
}
extern int __real_LiGetPendingVideoFrames(void);
int __wrap_LiGetPendingVideoFrames(void) {
    return atomic_load(&routing) ? (int)submit_depth : __real_LiGetPendingVideoFrames();
}
extern bool __real_LiGetEstimatedRttInfo(uint32_t *,uint32_t *);
bool __wrap_LiGetEstimatedRttInfo(uint32_t *r,uint32_t *v) {
    if (!atomic_load(&routing)) return __real_LiGetEstimatedRttInfo(r,v);
    if (r) *r=ml_rs_stat(RS_RTT);
    if (v) *v=ml_rs_stat(RS_VAR);
    return ml_rs_stat(RS_RTT)!=0;
}
extern void __real_LiRequestIdrFrame(void);
void __wrap_LiRequestIdrFrame(void) {
    if (atomic_load(&routing)) ml_rs_idr();
    else __real_LiRequestIdrFrame();
}

// Exercise the installed ABI and Rust media receiver without a game or UI.
extern int ml_rs_layout(size_t,size_t,size_t,size_t,size_t);
extern int ml_rs_replay(uint32_t,uint32_t *);
int rust_offline_check(void) {
    if (ml_rs_layout(sizeof(rs_launch_t),sizeof(rs_part_t),sizeof(rs_picture_t),
                     sizeof(rs_sink_t),sizeof(rs_input_t))) return 10;
    for (uint32_t i=0;i<9;i++) {
        uint32_t r[4]={0};
        if (ml_rs_replay(i,r) || r[0]<480 || !r[2] || r[2]>120 ||
            (i<=6 && r[2]!=120) || (i>=1 && i<=3 && !r[1]) ||
            (i>=7 && (!r[3] || r[2]==120))) return (int)i+11;
    }
    return 0;
}
