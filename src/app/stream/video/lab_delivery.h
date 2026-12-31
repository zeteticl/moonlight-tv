#pragma once

#include <stdbool.h>
#include <Limelight.h>

static inline int lab_video_capabilities(int flags, bool queued) {
    return queued ? flags & ~CAPABILITY_DIRECT_SUBMIT : flags;
}
