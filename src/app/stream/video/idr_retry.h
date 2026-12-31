#pragma once

#include <stdbool.h>
#include <stdint.h>

// Only the receive thread uses this state. The first complete frame after
// loss can request an IDR immediately. Repeated losses during that same wait
// share one pending retry, serviced by a later complete frame, never a timer.
typedef struct {
    uint64_t sent_ms;
    bool sent;
    bool pending;
} idr_retry_t;

static inline bool idr_retry_due(idr_retry_t *retry, bool new_loss, uint64_t now_ms) {
    retry->pending |= new_loss;
    if (!retry->pending) {
        return false;
    }
    if (retry->sent && now_ms - retry->sent_ms < 200) {
        return false;
    }
    retry->sent = true;
    retry->sent_ms = now_ms;
    retry->pending = false;
    return true;
}

// Set before LiStartConnection. The decoder thread may drain the atomic counter.
void ml_lab_limit(bool on);
unsigned ml_lab_requests(void);
unsigned ml_lab_key_delay(void);
unsigned ml_lab_rtp_bytes(void);
