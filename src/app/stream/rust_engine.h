#pragma once
#include <stdint.h>
#include <Limelight.h>

typedef struct session_t session_t;
int rust_start(session_t *session, int mask, CONNECTION_LISTENER_CALLBACKS *callbacks);
void rust_stop(void);

enum { RS_RTT, RS_VAR, RS_FEATURES, RS_QUEUE, RS_AUDIO_MS, RS_IDR, RS_OVERFLOW,
       RS_SKIPPED, RS_AUDIO_LOST, RS_ASSEMBLY_MAX, RS_PACKETS, RS_SEQ_GAPS, RS_LATE, RS_FEC };
uint32_t ml_rs_stat(uint32_t which);
