#pragma once
#include <stdint.h>
#include <Limelight.h>

typedef struct session_t session_t;
int rust_start(session_t *session, int mask, CONNECTION_LISTENER_CALLBACKS *callbacks);
void rust_stop(void);

enum { RS_RTT, RS_VAR, RS_FEATURES, RS_QUEUE, RS_AUDIO_MS, RS_IDR, RS_OVERFLOW,
       RS_SKIPPED, RS_AUDIO_LOST, RS_ASSEMBLY_MAX, RS_PACKETS, RS_SEQ_GAPS, RS_LATE, RS_FEC, RS_DRIVER_US, RS_PEAK, RS_PENDING, RS_OLDEST, RS_FRAME,
       RS_LOSS_IDR, RS_DECODER_IDR, RS_QUEUE_IDR, RS_WATCHDOG_IDR, RS_RTP_BYTES, RS_COMPLETE_AGE, RS_KEY_DELAY,
       RS_PACKET_GAP, RS_FRAME_RTP };
uint32_t ml_rs_stat(uint32_t which);
