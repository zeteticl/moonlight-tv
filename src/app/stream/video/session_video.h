#pragma once

#include <stdbool.h>
#include "lab_policy.h"
void vdec_log_pump(void);
void lab_log_report(char *buf, size_t size);
#include "lab_options.h"
void lab_test_start(lab_options_t *l,uint32_t host,int game);
int lab_auto_engine(uint32_t host,int game,int width,int height,int fps,int kbps,
                    int budget,int audio,bool rust,int *matched_audio);
void lab_test_mark(int mode,int status,int error);
void lab_test_finish(int mode,int error,bool stopped);
bool lab_test_ready(void);
void lab_test_report(int mode, char *buf, size_t n);
int lab_test_completed(lab_result_t runs[LAB_MODE_COUNT]);
void lab_last_run(int mode, char *buf, size_t size);

#include <Limelight.h>

extern struct AUDIO_INFO audio_stream_info;

/**
 * Tell the decode side whether video stats are being shown. Turning them on starts a new epoch, so snapshots
 * taken before that are recognisable as stale. Safe to call from any thread.
 */
void vdec_stats_set_enabled(bool enabled);

/** Current stats epoch; changes whenever stats are switched on and whenever a new stream starts. */
int vdec_stats_epoch(void);
bool vdec_stats_visible(void);

extern DECODER_RENDERER_CALLBACKS ss4s_dec_callbacks;

