#pragma once
#include "lab_grid.h"

static inline void lab_content(lab_grid_t *g, lv_obj_t *view, bool *values[LAB_COUNT]) {
    const char *copy[] = {
        locstr("Moonlight Lab"),
        locstr("OK to toggle   /   Back to return"),
        locstr("PLAYBACK"),
        locstr("MENU AND LOGS"),
        locstr("On"),
        locstr("Off"),
        locstr("Stream changes apply next session. Logs stay on this TV. Each logged session replaces the last (1 MiB max). No video, audio, addresses or pairing data."),
    };
    lab_grid_create(g, view, copy);
    lab_grid_add(g, view, 0, values[0], locstr("Keyframe retry limit"),
                 locstr("Request immediately. Wait 200 ms before retrying during the same interruption."),
                 copy[4], copy[5]);
    lab_grid_add(g, view, 1, values[1], locstr("Decoder recovery"),
                 locstr("Skip an extra refresh if the first frame after a pause is already a keyframe."),
                 copy[4], copy[5]);
    lab_grid_add(g, view, 2, values[2], locstr("Unique frame count"),
                 locstr("Ignore repeated or late frames in received FPS. Turn off to count every arrival."),
                 copy[4], copy[5]);
    lab_grid_add(g, view, 3, values[3], locstr("Video bitrate"),
                 locstr("Show received video Mbps in Performance, calculated from compressed bytes per second."),
                 copy[4], copy[5]);
    lab_grid_add(g, view, 4, values[4], locstr("Fast menus"),
                 locstr("Reduce animations and refresh on arrow presses. Reopen Settings for all changes."),
                 copy[4], copy[5]);
    lab_grid_add(g, view, 5, values[5], locstr("Benchmark #640"),
                 locstr("Log frames, copy time, decoder feed time, latency and RTT each second, even with the panel closed."),
                 copy[4], copy[5]);
    lab_grid_add(g, view, 6, values[6], locstr("Bitrate history"),
                 locstr("Log Mbps, frame gaps, decoder pauses and keyframe requests. Gaps alone do not prove packet loss."),
                 copy[4], copy[5]);
    lab_grid_add(g, view, 7, values[7], locstr("App CPU and memory"),
                 locstr("Log CPU and memory for this app only. Multiple cores can exceed 100%. Temperature is unavailable."),
                 copy[4], copy[5]);
}
