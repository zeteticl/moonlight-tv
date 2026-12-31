// Offline replay against moonlight-common-c's actual VideoDepacketizer.c.
// Feed one-packet synthetic HEVC frames. No sockets, UI, decoder or real time.
#include "Limelight-internal.h"
#include "frame_stats.h"
#include "lab_delivery.h"
#include "idr_retry.h"
#include <stdio.h>

#define CHECK(x) do { if (!(x)) { fprintf(stderr, "line %d failed: %s\n", __LINE__, #x); exit(1); } } while (0)

static uint64_t now_ms;
static unsigned requests, submissions;
int AppVersionQuad[4] = {7, 1, 450, -1};
int NegotiatedVideoFormat = VIDEO_FORMAT_H265;
STREAM_CONFIGURATION StreamConfig = {.packetSize = 1024};
CONNECTION_LISTENER_CALLBACKS ListenerCallbacks;

static int submitted(PDECODE_UNIT unit) {
    CHECK(unit->fullLength > 0);
    submissions++;
    return DR_OK;
}

DECODER_RENDERER_CALLBACKS VideoCallbacks = {
    .submitDecodeUnit = submitted, .capabilities = CAPABILITY_DIRECT_SUBMIT
};

uint64_t PltGetMillis(void) { return now_ms; }
uint64_t PltGetMicroseconds(void) { return 1000 * now_ms; }
void LiRequestIdrFrame(void) { requests++; }
bool LiGetCurrentHostDisplayHdrMode(void) { return false; }
bool isReferenceFrameInvalidationEnabled(void) { return false; }
void connectionDetectedFrameLoss(uint32_t first, uint32_t last) { abort(); }
void connectionReceivedCompleteFrame(uint32_t index, bool ltr) {}
void notifyKeyFrameReceived(void) {}

// Queued tests place a deterministic one-slot handoff in front of the
// real common-c completion path. No OS scheduling or decoder is simulated.
static void *pending;
static bool overflow;
int LbqInitializeLinkedBlockingQueue(PLINKED_BLOCKING_QUEUE q, int capacity) { return 0; }
PLINKED_BLOCKING_QUEUE_ENTRY LbqDestroyLinkedBlockingQueue(PLINKED_BLOCKING_QUEUE q) { return NULL; }
PLINKED_BLOCKING_QUEUE_ENTRY LbqFlushQueueItems(PLINKED_BLOCKING_QUEUE q) { return NULL; }
int LbqGetItemCount(PLINKED_BLOCKING_QUEUE q) { return 0; }
void LbqSignalQueueShutdown(PLINKED_BLOCKING_QUEUE q) {}
void LbqSignalQueueUserWake(PLINKED_BLOCKING_QUEUE q) {}
int LbqOfferQueueItem(PLINKED_BLOCKING_QUEUE q, void *item, PLINKED_BLOCKING_QUEUE_ENTRY entry) {
    CHECK(!(VideoCallbacks.capabilities & CAPABILITY_DIRECT_SUBMIT));
    if (overflow) return LBQ_BOUND_EXCEEDED;
    CHECK(!pending);
    pending = item;
    return LBQ_SUCCESS;
}
int LbqWaitForQueueElement(PLINKED_BLOCKING_QUEUE q, void **item) { abort(); }
int LbqPollQueueElement(PLINKED_BLOCKING_QUEUE q, void **item) {
    if (!pending) return LBQ_NO_ELEMENT;
    *item = pending;
    pending = NULL;
    return LBQ_SUCCESS;
}
int LbqPeekQueueElement(PLINKED_BLOCKING_QUEUE q, void **item) { abort(); }

static void frame(uint32_t index, uint64_t timestamp, bool keyframe) {
    static const uint8_t idr[] = {
        0,0,0,1, 0x40,1,0xaa, 0,0,0,1, 0x42,1,0xbb,
        0,0,0,1, 0x44,1,0xcc, 0,0,0,1, 0x26,1,0xdd
    };
    static const uint8_t delta[] = {0,0,0,1, 0x02,1,0xee};
    now_ms = timestamp;
    size_t size = keyframe ? sizeof(idr) : sizeof(delta);
    RTPV_QUEUE_ENTRY entry = {0};
    entry.receiveTimeUs = timestamp * 1000;
    entry.length = (int) (sizeof(RTP_PACKET) + sizeof(NV_VIDEO_PACKET) + 8 + size);
    entry.packet = calloc(1, entry.length);
    CHECK(entry.packet);
    PNV_VIDEO_PACKET packet = (PNV_VIDEO_PACKET) (entry.packet + 1);
    packet->streamPacketIndex = index << 8;
    packet->frameIndex = index;
    packet->flags = FLAG_SOF | FLAG_EOF | FLAG_CONTAINS_PIC_DATA;
    uint8_t *header = (uint8_t *) (packet + 1);
    header[0] = 1;
    header[3] = keyframe ? 2 : 1;
    memcpy(header + 8, keyframe ? idr : delta, size);
    queueRtpPacket(&entry);
    if (pending) {
        VIDEO_FRAME_HANDLE handle;
        PDECODE_UNIT du;
        CHECK(LiPollNextVideoFrame(&handle, &du));
        CHECK((uint32_t)du->frameNumber == index);
        LiCompleteVideoFrame(handle, submitted(du));
    }
}

static void test_recovery(void) {
    initializeVideoDepacketizer(StreamConfig.packetSize);
    frame(1, 1, true);
    CHECK(submissions == 1 && requests == 0);
    // At 60 fps deliver every second frame for one second, as in issue #639.
    for (unsigned i = 0; i < 30; i++) {
        frame(3 + 2 * i, 20 + i * 1000 / 30, false);
        if (i == 0) CHECK(requests == 1);
    }
    printf("Requests in one second of alternating loss: %u\n", requests);
    CHECK(requests == (LIMITED_RETRIES ? 5 : 30));
    CHECK(submissions == 1);
    // The last gap must still get a retry once complete packets resume.
    frame(62, 1019, false);
    CHECK(requests == (LIMITED_RETRIES ? 5 : 30));
    frame(63, 1020, false);
    CHECK(requests == (LIMITED_RETRIES ? 6 : 30));
    unsigned before = requests;
    frame(64, 1025, true);
    frame(65, 1030, false);
    CHECK(submissions == 3 && requests == before);
    frame(67, 1040, false);
    CHECK(requests == before + 1);
    frame(69, 1060, false);
    frame(70, 1070, true);
    frame(71, 1290, false);
    CHECK(submissions == 5 && requests == before + (LIMITED_RETRIES ? 1 : 2));
    frame(73, 1300, false);
    before = requests;
    destroyVideoDepacketizer();
    initializeVideoDepacketizer(StreamConfig.packetSize);
    frame(2, 1310, false);
    CHECK(requests == before + 1);
    destroyVideoDepacketizer();
}

static void test_measurements(void) {
    video_sequence_t sequence = {0};
    CHECK(video_frame_advance(&sequence, 100) == 1);
    for (uint32_t i = 101; i <= 120; i++) CHECK(video_frame_advance(&sequence, i) == 1);
    CHECK(video_frame_advance(&sequence, 120) == 0);
    CHECK(video_frame_advance(&sequence, 118) == 0);
    CHECK(video_frame_advance(&sequence, 122) == 2);
    CHECK(video_frame_advance(&sequence, 123) == 1);

    sequence = (video_sequence_t) {0};
    CHECK(video_frame_advance(&sequence, INT32_MAX) == 1);
    CHECK(video_frame_advance(&sequence, (uint32_t) INT32_MIN) == 1);
    sequence = (video_sequence_t) {0};
    CHECK(video_frame_advance(&sequence, UINT32_MAX - 1) == 1);
    CHECK(video_frame_advance(&sequence, 0) == 2);
    CHECK(video_frame_advance(&sequence, 1) == 1);

    host_latency_t latency = {0};
    host_latency_add(&latency, 0);
    CHECK(latency.samples == 0);
    host_latency_add(&latency, 30);
    host_latency_add(&latency, 0);
    host_latency_add(&latency, 50);
    CHECK(latency.samples == 2 && host_latency_ms(&latency) == 4.0f);
}

int main(void) {
#ifdef RUNTIME_OFF
    extern void ml_lab_limit(bool);
    ml_lab_limit(false);
#endif
    test_measurements();
    CHECK(lab_video_capabilities(CAPABILITY_DIRECT_SUBMIT | 0x400, true) == 0x400);
    CHECK(lab_video_capabilities(CAPABILITY_DIRECT_SUBMIT, false) == CAPABILITY_DIRECT_SUBMIT);
#ifdef QUEUED_TEST
    VideoCallbacks.capabilities = lab_video_capabilities(VideoCallbacks.capabilities, true);
    initializeVideoDepacketizer(StreamConfig.packetSize);
    overflow = true;
    frame(1, 10, true);
    CHECK(requests == 1 && !pending && submissions == 0);
    overflow = false;
    frame(2, 20, true);
    CHECK(submissions == 1);
    destroyVideoDepacketizer();
    requests = submissions = 0;
#endif
    test_recovery();
#if LIMITED_RETRIES
    CHECK(ml_lab_requests() > 0);
    CHECK(ml_lab_requests() == 0);
#endif
    puts("PASS video sequence, host latency, IDR retry and recovery");
    return 0;
}
