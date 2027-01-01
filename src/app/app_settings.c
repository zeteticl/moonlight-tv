#include "stream/video/lab_policy.h"
#include "stream_preset.h"
#include "app_settings.h"
#include "config.h"

#include <stdlib.h>
#include <string.h>
#include <errno.h>
#ifdef TARGET_WEBOS
#include <unistd.h>
#endif

#include <ini.h>

#include "util/ini_ext.h"
#include "util/nullable.h"
#include "util/path.h"
#include "util/i18n.h"

#include "ini_writer.h"

static int find_ch_idx_by_config(int config);

static int find_ch_idx_by_value(const char *value);

static const char *serialize_audio_config(int config);

static int parse_audio_config(const char *value);

static const char *indexed_setting_serialize(const char *const values[], size_t count, int value, int fallback);

static int indexed_setting_parse(const char *value, const char *const values[], size_t count, int fallback);

static int settings_parse(app_settings_t *config, const char *section, const char *name, const char *value);

static void set_string(char **field, const char *value);

static void set_int(int *field, const char *value);


#define SETTINGS_COUNT(values) (sizeof(values) / sizeof((values)[0]))

static const char *const touchpad_mode_values[] = {"mouse", "native"};

const audio_config_entry_t audio_configs[] = {
        {AUDIO_CONFIGURATION_STEREO,      "stereo", translatable("Stereo")},
        {AUDIO_CONFIGURATION_51_SURROUND, "5.1ch",  translatable("5.1 Surround")},
        {AUDIO_CONFIGURATION_71_SURROUND, "7.1ch",  translatable("7.1 Surround")},
};
const size_t audio_config_len = sizeof(audio_configs) / sizeof(audio_config_entry_t);

void settings_initialize(app_settings_t *config, char *conf_dir) {
    memset(config, 0, sizeof(CONFIGURATION));
    LiInitializeStreamConfiguration(&config->stream);

    config->stream.width = 1280;
    config->stream.height = 720;
    config->stream.fps = 60;
    config->stream.bitrate = settings_optimal_bitrate(NULL, 1280, 720, 60);
    config->stream.packetSize = 1392;
    config->stream.streamingRemotely = STREAM_CFG_AUTO;
    config->stream.audioConfiguration = AUDIO_CONFIGURATION_STEREO;

    config->debug_level = 0;
    set_string(&config->language, "auto");
    set_string(&config->audio_backend, "auto");
    set_string(&config->decoder, "auto");
    config->audio_device = NULL;
    config->sops = true;
    config->wol_keep_retrying = false;
    config->localaudio = false;
    config->fullscreen = true;
    if (!config->fullscreen) {
        config->window_state.w = 1280;
        config->window_state.h = 720;
    }
    // TODO make this automatic
    config->unsupported = true;
    config->quitappafter = false;
    config->viewonly = false;
    config->rotate = 0;
    config->absmouse = true;
    config->virtual_mouse = false;
    config->touchpad_mode = TOUCHPAD_MODE_NATIVE;
    config->touchpad_speed = TOUCHPAD_SPEED_DEFAULT;
    config->touchpad_multitouch = true;
    config->touchpad_natural_scroll = true;
    config->hdr = false;
    config->hevc = true;
    config->av1 = false;
    config->stick_deadzone = 7;
    config->lab.sweep_strength = 50;
    config->lab.sweep_period = 750;
    config->lab.test_seconds = 30;
    ml_stream_defaults(&config->lab);
    config->lab.engine = LAB_LOW;
    config->lab.rust_test = true;
    config->lab.rust_diagnostics = false;
    config->lab.adaptive_rate = false;
    config->lab.floor_mbps = 5;
    config->lab.cap_mbps = 0;
    config->lab.priority = 1;
    config->lab.recovery = 1;
    config->lab.watchdog = true;
    config->lab.retry = 0;
    config->lab.fallback = false;
    config->lab.dashboard = true;
    config->lab.graph = true;
    config->lab.compare = true;
    config->lab.hints = true;
    config->lab.audio_queue = 3; // Auto
    config->lab.protect_local = true;
    config->lab.guard_60 = true;
    config->lab.overlay_period = 1;
    config->lab.touch = 0;
    config->lab.gestures = true;
    config->lab.pinch = false;
    config->lab.pad_scale = 1;
    config->lab.pad_alpha = 1;
    config->lab.pad_top = false;
    config->lab.menu_mode = 2;
    config->lab.page_cache = 1;
    config->lab.instant_dropdown = true;
    config->lab.stall_recovery = true;
    config->lab.no_scroll_anim = true;
    config->lab.reduce_text = true;
    config->lab.dynamic_poll = true;
    config->lab.merge_updates = true;
    config->lab.lightweight = true;
    config->lab.ui_diagnostics = false;
    config->lab.ui_overlay = false;
    config->lab.sidebar = true;
    config->lab.compact = false;
    config->lab.recents = false;
    config->lab.profile = 0;
    config->lab.remember = 0;
    config->lab.quick = true;
    config->lab.queued_video = false;
    config->lab.pin_stats = false;
    config->lab.fast_ui = true;
    config->lab.trace = false;
    config->lab.idle_stream = true;
    config->lab.catchup = true;
    config->lab.quiet_cpu = false;
    config->lab.auto_engine = false;
    config->lab.rust_drain = true;
    config->lab.smart_rate = true;
    config->lab.fec_drain = true;
    config->lab.fast_keyframe = false;
    config->lab.burst_guard = true;
    config->lab.burst_pace = true;
    config->lab.host_timing = true;
    config->lab.fec_advice = true;
    config->lab.jitter_buffer = true;
    config->lab.pacing = true;
    config->lab.system = false;
    config->lab.history = false;
    config->lab.bench = false;
    config->lab.bitrate = true;
    config->lab.resume = true;
    config->lab.unique_frames = true;
    config->lab.idr_limit = true;

    config->conf_dir = conf_dir;
    config->ini_path = path_join(conf_dir, CONF_NAME_MOONLIGHT);
    config->condb_path = path_join(conf_dir, "gamecontrollerdb.txt");
    config->key_dir = path_join(conf_dir, "key");
}

bool settings_read(app_settings_t *config) {
    return ini_parse(config->ini_path, (ini_handler) settings_parse, config) == 0;
}

bool settings_save(app_settings_t *config) {
    if (config->ini_path == NULL) {
        return false;
    }
#ifdef TARGET_WEBOS
    // Keep the last readable configuration if a write fails or the app is suspended.
    char pending[1024];
    int n = snprintf(pending,sizeof(pending),"%s.XXXXXX",config->ini_path);
    if (n <= 0 || (size_t)n >= sizeof(pending)) return false;
    int fd = mkstemp(pending);
    if (fd < 0) return false;
    FILE *fp = fdopen(fd,"w");
    if (!fp) {
        close(fd);
        unlink(pending);
        return false;
    }
#else
    FILE *fp = fopen(config->ini_path, "w");
    if (!fp) return false;
#endif
    ini_write_string(fp, "language", config->language);
    ini_write_bool(fp, "fullscreen", config->fullscreen);
    ini_write_int(fp, "debug_level", config->debug_level);

    ini_write_section(fp, "streaming");
    ini_write_int(fp, "width", config->stream.width);
    ini_write_int(fp, "height", config->stream.height);
    ini_write_int(fp, "net_fps", config->stream.fps);
    ini_write_int(fp, "bitrate", config->stream.bitrate);
    ini_write_int(fp, "packetsize", config->stream.packetSize);
    ini_write_int(fp, "rotate", config->rotate);

    ini_write_section(fp, "host");
    ini_write_bool(fp, "sops", config->sops);
    ini_write_bool(fp, "wol_keep_retrying", config->wol_keep_retrying);
    ini_write_bool(fp, "localaudio", config->localaudio);
    ini_write_bool(fp, "quitappafter", config->quitappafter);
    ini_write_bool(fp, "viewonly", config->viewonly);

    ini_write_section(fp, "input");
    ini_write_bool(fp, "absmouse", config->absmouse);
    ini_write_bool(fp, "virtual_mouse", config->virtual_mouse);
    ini_write_string(fp, "touchpad_mode",
                     indexed_setting_serialize(touchpad_mode_values,
                                               SETTINGS_COUNT(touchpad_mode_values),
                                               config->touchpad_mode, TOUCHPAD_MODE_NATIVE));
    ini_write_int(fp, "touchpad_speed", config->touchpad_speed);
    ini_write_bool(fp, "touchpad_multitouch", config->touchpad_multitouch);
    ini_write_bool(fp, "touchpad_natural_scroll", config->touchpad_natural_scroll);
#if FEATURE_INPUT_EVMOUSE
    ini_write_bool(fp, "hardware_mouse", config->hardware_mouse);
#endif
    ini_write_bool(fp, "swap_abxy", config->swap_abxy);
    ini_write_int(fp, "stick_deadzone", config->stick_deadzone);
    ini_write_bool(fp, "syskey_capture", config->syskey_capture);
    for (int i = 0; i < LAB_SLOTS && config->slots[i].host; ++i) {
        const lab_slot_t *s = &config->slots[i];
        fprintf(fp,"lab_slot%d=%u,%d,%d\n",i,s->host,s->game,s->profile);
    }
    ini_write_int(fp, "lab_sweep_strength", config->lab.sweep_strength);
    ini_write_int(fp, "lab_sweep_period", config->lab.sweep_period);
    ini_write_bool(fp, "lab_sweep_reverse", config->lab.sweep_reverse);
    ini_write_int(fp, "lab_test_seconds", config->lab.test_seconds);
    ini_write_int(fp, "lab_engine", config->lab.engine);
    ini_write_string(fp, "lab_stream_preset", ml_preset_key(config->lab.stream_preset));
    ini_write_bool(fp, "lab_recommended", config->lab.recommended);
    ini_write_int(fp, "lab_budget", config->lab.rate_mode);
    ini_write_int(fp, "lab_overlay_period", config->lab.overlay_period);
    ini_write_bool(fp, "lab_protect_local", config->lab.protect_local);
    ini_write_bool(fp, "lab_guard_60", config->lab.guard_60);
    ini_write_bool(fp, "lab_compare_1080", config->lab.compare_1080);
    ini_write_bool(fp, "lab_save_scores", config->lab.save_scores);
    for(int i=0;i<5;i++) if(config->lab.scores[i][0]) {
        char key[32];
        snprintf(key,sizeof(key),"lab_score_%d",i);
        ini_write_string(fp,key,config->lab.scores[i]);
    }
    ini_write_bool(fp, "lab_rust_test", config->lab.rust_test);
    ini_write_bool(fp, "lab_rust_diagnostics", config->lab.rust_diagnostics);
    ini_write_bool(fp, "lab_adaptive_rate", config->lab.adaptive_rate);
    ini_write_int(fp, "lab_floor_mbps", config->lab.floor_mbps);
    ini_write_int(fp, "lab_cap_mbps", config->lab.cap_mbps);
    ini_write_int(fp, "lab_priority", config->lab.priority);
    ini_write_int(fp, "lab_recovery", config->lab.recovery);
    ini_write_bool(fp, "lab_watchdog", config->lab.watchdog);
    ini_write_int(fp, "lab_retry", config->lab.retry);
    ini_write_bool(fp, "lab_fallback", config->lab.fallback);
    ini_write_bool(fp, "lab_dashboard", config->lab.dashboard);
    ini_write_bool(fp, "lab_graph", config->lab.graph);
    ini_write_bool(fp, "lab_compare", config->lab.compare);
    ini_write_bool(fp, "lab_hints", config->lab.hints);
    ini_write_int(fp, "lab_audio_queue", config->lab.audio_queue);
    ini_write_int(fp, "lab_touch", config->lab.touch);
    ini_write_bool(fp, "lab_gestures", config->lab.gestures);
    ini_write_bool(fp, "lab_pinch", config->lab.pinch);
    ini_write_int(fp, "lab_pad_scale", config->lab.pad_scale);
    ini_write_int(fp, "lab_pad_alpha", config->lab.pad_alpha);
    ini_write_bool(fp, "lab_pad_top", config->lab.pad_top);
    ini_write_int(fp, "lab_menu_mode", config->lab.menu_mode);
    ini_write_int(fp, "lab_page_cache", config->lab.page_cache);
    ini_write_bool(fp, "lab_instant_dropdown", config->lab.instant_dropdown);
    ini_write_bool(fp, "lab_stall_recovery", config->lab.stall_recovery);
    ini_write_bool(fp, "lab_no_scroll_anim", config->lab.no_scroll_anim);
    ini_write_bool(fp, "lab_reduce_text", config->lab.reduce_text);
    ini_write_bool(fp, "lab_dynamic_poll", config->lab.dynamic_poll);
    ini_write_bool(fp, "lab_merge_updates", config->lab.merge_updates);
    ini_write_bool(fp, "lab_lightweight", config->lab.lightweight);
    ini_write_bool(fp, "lab_ui_diagnostics", config->lab.ui_diagnostics);
    ini_write_bool(fp, "lab_ui_overlay", config->lab.ui_overlay);
    ini_write_bool(fp, "lab_sidebar", config->lab.sidebar);
    ini_write_bool(fp, "lab_compact", config->lab.compact);
    ini_write_bool(fp, "lab_recents", config->lab.recents);
    ini_write_int(fp, "lab_profile", config->lab.profile);
    ini_write_int(fp, "lab_remember", config->lab.remember);
    ini_write_bool(fp, "lab_quick", config->lab.quick);
    ini_write_bool(fp, "lab_queued_video", config->lab.engine == 1);
    ini_write_bool(fp, "lab_pin_stats", config->lab.pin_stats);
    ini_write_bool(fp, "lab_fast_ui", config->lab.fast_ui);
    ini_write_bool(fp, "lab_idle_stream", config->lab.idle_stream);
    ini_write_bool(fp, "lab_trace", config->lab.trace);
    ini_write_bool(fp, "lab_catchup", config->lab.catchup);
    ini_write_bool(fp, "lab_quiet_cpu", config->lab.quiet_cpu);
    ini_write_bool(fp, "lab_auto_engine", config->lab.auto_engine);
    ini_write_bool(fp, "lab_rust_drain", config->lab.rust_drain);
    ini_write_bool(fp, "lab_smart_rate", config->lab.smart_rate);
    ini_write_bool(fp, "lab_fec_drain", config->lab.fec_drain);
    ini_write_bool(fp, "lab_fast_keyframe", config->lab.fast_keyframe);
    ini_write_bool(fp, "lab_burst_guard", config->lab.burst_guard);
    ini_write_bool(fp, "lab_burst_pace", config->lab.burst_pace);
    ini_write_bool(fp, "lab_host_timing", config->lab.host_timing);
    ini_write_bool(fp, "lab_fec_advice", config->lab.fec_advice);
    ini_write_bool(fp, "lab_jitter_buffer", config->lab.jitter_buffer);
    ini_write_bool(fp, "lab_pacing", config->lab.pacing);
    ini_write_bool(fp, "lab_system", config->lab.system);
    ini_write_bool(fp, "lab_history", config->lab.history);
    ini_write_bool(fp, "lab_bench", config->lab.bench);
    ini_write_bool(fp, "lab_bitrate", config->lab.bitrate);
    ini_write_bool(fp, "lab_resume", config->lab.resume);
    ini_write_bool(fp, "lab_unique_frames", config->lab.unique_frames);
    ini_write_bool(fp, "lab_idr_limit", config->lab.idr_limit);

    ini_write_section(fp, "video");
    ini_write_string(fp, "decoder", config->decoder);
    ini_write_bool(fp, "hdr", config->hdr);
    ini_write_bool(fp, "hevc", config->hevc);
    ini_write_bool(fp, "av1", config->av1);

    ini_write_section(fp, "audio");
    ini_write_string(fp, "backend", config->audio_backend);
    if (config->audio_device && config->audio_device[0]) {
        ini_write_string(fp, "device", config->audio_device);
    }
    ini_write_string(fp, "surround", serialize_audio_config(config->stream.audioConfiguration));

    if (!config->fullscreen) {
        ini_write_section(fp, "window");
        ini_write_int(fp, "x", config->window_state.x);
        ini_write_int(fp, "y", config->window_state.y);
        ini_write_int(fp, "width", config->window_state.w);
        ini_write_int(fp, "height", config->window_state.h);
    }

#ifdef TARGET_WEBOS
    bool complete = !ferror(fp) && fflush(fp)==0;
    if (fclose(fp)!=0) complete=false;
    if (complete && rename(pending,config->ini_path)==0) return true;
    unlink(pending);
    return false;
#else
    return fclose(fp) == 0;
#endif
}

void settings_clear(app_settings_t *config) {
    free_nullable(config->decoder);
    free_nullable(config->audio_backend);
    free_nullable(config->audio_device);
    free_nullable(config->language);
    free_nullable(config->ini_path);
    free_nullable(config->condb_path);
    free_nullable(config->key_dir);
}

int settings_optimal_bitrate(const SS4S_VideoCapabilities *capabilities, int w, int h, int fps) {
    if (fps <= 0) {
        fps = 60;
    }
    int kbps = w * h / 150;
    switch (RES_MERGE(w, h)) {
        case RES_720P:
            kbps = 5000;
            break;
        case RES_1080P:
            kbps = 10000;
            break;
        case RES_1440P:
            kbps = 20000;
            break;
        case RES_1800P:
        case RES_4K:
            kbps = 25000;
            break;
    }
    unsigned int suggested_max = 0;
    if (capabilities != NULL) {
        suggested_max = capabilities->suggestedBitrate;
        if (suggested_max == 0) {
            suggested_max = capabilities->maxBitrate;
        }
    }
    int calculated = kbps * fps / 30;
    if (suggested_max == 0) {
        return calculated;
    }
    return (int) (calculated < suggested_max ? calculated : suggested_max);
}


bool audio_config_valid(int config) {
    return find_ch_idx_by_config(config) >= 0;
}

const char *serialize_audio_config(int config) {
    return audio_configs[find_ch_idx_by_config(config)].value;
}

int parse_audio_config(const char *value) {
    int index = value ? find_ch_idx_by_value(value) : -1;
    if (index < 0) {
        index = 0;
    }
    return audio_configs[index].configuration;
}

int find_ch_idx_by_config(int config) {
    for (int i = 0; i < audio_config_len; i++) {
        if (audio_configs[i].configuration == config) {
            return i;
        }
    }
    return -1;
}

int find_ch_idx_by_value(const char *value) {
    for (int i = 0; i < audio_config_len; i++) {
        if (strcmp(audio_configs[i].value, value) == 0) {
            return i;
        }
    }
    return -1;
}

static const char *indexed_setting_serialize(const char *const values[], size_t count,
                                             int value, int fallback) {
    if ((unsigned int) value >= count) {
        value = fallback;
    }
    return values[value];
}

static int indexed_setting_parse(const char *value, const char *const values[],
                                 size_t count, int fallback) {
    if (value != NULL) {
        for (size_t i = 0; i < count; ++i) {
            if (strcmp(value, values[i]) == 0) {
                return (int) i;
            }
        }
    }
    return fallback;
}

static int settings_parse(app_settings_t *config, const char *section, const char *name, const char *value) {
    if (INI_FULL_MATCH("streaming", "width")) {
        set_int(&config->stream.width, value);
    } else if (INI_FULL_MATCH("streaming", "height")) {
        set_int(&config->stream.height, value);
    } else if (INI_FULL_MATCH("streaming", "net_fps")) {
        set_int(&config->stream.fps, value);
    } else if (INI_FULL_MATCH("streaming", "bitrate")) {
        set_int(&config->stream.bitrate, value);
    } else if (INI_FULL_MATCH("streaming", "packetsize")) {
        set_int(&config->stream.packetSize, value);
    } else if (INI_FULL_MATCH("streaming", "rotate")) {
        set_int(&config->rotate, value);
    } else if (INI_NAME_MATCH("hevc")) {
        config->hevc = INI_IS_TRUE(value);
    } else if (INI_NAME_MATCH("av1")) {
        config->av1 = INI_IS_TRUE(value);
    } else if (INI_NAME_MATCH("hdr")) {
        config->hdr = INI_IS_TRUE(value);
    } else if (INI_NAME_MATCH("surround")) {
        config->stream.audioConfiguration = parse_audio_config(value);
    } else if (INI_NAME_MATCH("sops")) {
        config->sops = INI_IS_TRUE(value);
    } else if (INI_NAME_MATCH("wol_keep_retrying")) {
        config->wol_keep_retrying = INI_IS_TRUE(value);
    } else if (INI_NAME_MATCH("localaudio")) {
        config->localaudio = INI_IS_TRUE(value);
    } else if (INI_NAME_MATCH("quitappafter")) {
        config->quitappafter = INI_IS_TRUE(value);
    } else if (INI_NAME_MATCH("viewonly")) {
        config->viewonly = INI_IS_TRUE(value);
    } else if (INI_NAME_MATCH("absmouse")) {
        config->absmouse = INI_IS_TRUE(value);
    } else if (INI_NAME_MATCH("virtual_mouse")) {
        config->virtual_mouse = INI_IS_TRUE(value);
    } else if (INI_NAME_MATCH("touchpad_mode")) {
        config->touchpad_mode = indexed_setting_parse(
                value, touchpad_mode_values, SETTINGS_COUNT(touchpad_mode_values),
                TOUCHPAD_MODE_NATIVE);
    } else if (INI_NAME_MATCH("touchpad_speed")) {
        set_int(&config->touchpad_speed, value);
        if (config->touchpad_speed < TOUCHPAD_SPEED_MIN) {
            config->touchpad_speed = TOUCHPAD_SPEED_MIN;
        } else if (config->touchpad_speed > TOUCHPAD_SPEED_MAX) {
            config->touchpad_speed = TOUCHPAD_SPEED_MAX;
        }
    } else if (INI_NAME_MATCH("touchpad_multitouch")) {
        config->touchpad_multitouch = INI_IS_TRUE(value);
    } else if (INI_NAME_MATCH("touchpad_natural_scroll")) {
        config->touchpad_natural_scroll = INI_IS_TRUE(value);
    } else if (INI_NAME_MATCH("hardware_mouse")) {
#if FEATURE_INPUT_EVMOUSE
        config->hardware_mouse = INI_IS_TRUE(value);
#endif
    } else if (INI_NAME_MATCH("stick_deadzone")) {
        set_int(&config->stick_deadzone, value);
        if (config->stick_deadzone < 0) {
            config->stick_deadzone = 0;
        } else if (config->stick_deadzone > 100) {
            config->stick_deadzone = 100;
        }
    } else if (INI_NAME_MATCH("swap_abxy")) {
        config->swap_abxy = INI_IS_TRUE(value);
    } else if (strncmp(name, "lab_slot", 8) == 0) {
        int i, game, profile;
        unsigned host;
        if (sscanf(name + 8, "%2d", &i) == 1 && i >= 0 && i < LAB_SLOTS &&
            sscanf(value,"%u,%d,%d", &host, &game, &profile) == 3 &&
            game >= 0 && profile >= 0 && profile <= 3)
            config->slots[i] = (lab_slot_t){host,game,profile};
    } else if (INI_NAME_MATCH("lab_sweep_strength")) {
        int v=0;
        set_int(&v,value);
        config->lab.sweep_strength=(v==25 || v==75 || v==100) ? v : 50;
    } else if (INI_NAME_MATCH("lab_sweep_period")) {
        int v=0;
        set_int(&v,value);
        config->lab.sweep_period=(v==500 || v==1000 || v==1500) ? v : 750;
    } else if (INI_NAME_MATCH("lab_sweep_reverse")) {
        config->lab.sweep_reverse=INI_IS_TRUE(value);
    } else if (INI_NAME_MATCH("lab_test_seconds")) {
        int secs=0;
        set_int(&secs,value);
        config->lab.test_seconds=(secs==15 || secs==60 || secs==120 || secs==180) ? secs : 30;
    } else if (INI_NAME_MATCH("lab_stream_preset")) {
        config->lab.stream_preset = ml_preset_parse(value);
    } else if (INI_NAME_MATCH("lab_recommended")) {
        config->lab.recommended = INI_IS_TRUE(value);
    } else if (INI_NAME_MATCH("lab_engine")) {
        set_int(&config->lab.engine, value);
        if (config->lab.engine < 0 || config->lab.engine >= LAB_MODE_COUNT) config->lab.engine = 0;
    } else if (INI_NAME_MATCH("lab_budget")) {
        int v=0; set_int(&v,value);
        config->lab.rate_mode=(v>=0 && v<=3)?v:0;
    } else if (INI_NAME_MATCH("lab_overlay_period")) {
        int v=0; set_int(&v,value);
        config->lab.overlay_period=(v==2||v==5)?v:1;
    } else if (INI_NAME_MATCH("lab_compare_1080")) {
        config->lab.compare_1080=INI_IS_TRUE(value);
    } else if (INI_NAME_MATCH("lab_guard_60")) {
        config->lab.guard_60=INI_IS_TRUE(value);
    } else if (INI_NAME_MATCH("lab_protect_local")) {
        config->lab.protect_local=INI_IS_TRUE(value);
    } else if (INI_NAME_MATCH("lab_save_scores")) {
        config->lab.save_scores=INI_IS_TRUE(value);
    } else if (INI_NAME_MATCH("lab_score_0")||INI_NAME_MATCH("lab_score_1")||
               INI_NAME_MATCH("lab_score_2")||INI_NAME_MATCH("lab_score_3")||INI_NAME_MATCH("lab_score_4")) {
        int slot=name[strlen(name)-1]-'0';
        snprintf(config->lab.scores[slot],sizeof(config->lab.scores[slot]),"%s",value);
    } else if (INI_NAME_MATCH("lab_rust_test")) {
        config->lab.rust_test = INI_IS_TRUE(value);
    } else if (INI_NAME_MATCH("lab_rust_diagnostics")) {
        config->lab.rust_diagnostics = INI_IS_TRUE(value);
    } else if (INI_NAME_MATCH("lab_adaptive_rate")) {
        config->lab.adaptive_rate = INI_IS_TRUE(value);
    } else if (INI_NAME_MATCH("lab_floor_mbps")) {
        set_int(&config->lab.floor_mbps, value);
        if (config->lab.floor_mbps < 0 || config->lab.floor_mbps > 10) config->lab.floor_mbps = 5;
    } else if (INI_NAME_MATCH("lab_cap_mbps")) {
        set_int(&config->lab.cap_mbps, value);
        if (config->lab.cap_mbps < 0 || config->lab.cap_mbps > 60) config->lab.cap_mbps = 0;
    } else if (INI_NAME_MATCH("lab_priority")) {
        set_int(&config->lab.priority, value);
        if (config->lab.priority < 0 || config->lab.priority > 2) config->lab.priority = 1;
    } else if (INI_NAME_MATCH("lab_recovery")) {
        set_int(&config->lab.recovery, value);
        if (config->lab.recovery < 0 || config->lab.recovery > 2) config->lab.recovery = 1;
    } else if (INI_NAME_MATCH("lab_watchdog")) {
        config->lab.watchdog = INI_IS_TRUE(value);
    } else if (INI_NAME_MATCH("lab_retry")) {
        set_int(&config->lab.retry, value);
        if (config->lab.retry < 0 || config->lab.retry > 2) config->lab.retry = 0;
    } else if (INI_NAME_MATCH("lab_fallback")) {
        config->lab.fallback = INI_IS_TRUE(value);
    } else if (INI_NAME_MATCH("lab_dashboard")) {
        config->lab.dashboard = INI_IS_TRUE(value);
    } else if (INI_NAME_MATCH("lab_graph")) {
        config->lab.graph = INI_IS_TRUE(value);
    } else if (INI_NAME_MATCH("lab_compare")) {
        config->lab.compare = INI_IS_TRUE(value);
    } else if (INI_NAME_MATCH("lab_hints")) {
        config->lab.hints = INI_IS_TRUE(value);
    } else if (INI_NAME_MATCH("lab_audio_queue")) {
        set_int(&config->lab.audio_queue, value);
        if (config->lab.audio_queue < 0 || config->lab.audio_queue > 3) config->lab.audio_queue = 0;
    } else if (INI_NAME_MATCH("lab_touch")) {
        set_int(&config->lab.touch, value);
        if (config->lab.touch < 0 || config->lab.touch > 3) config->lab.touch = 0;
    } else if (INI_NAME_MATCH("lab_gestures")) {
        config->lab.gestures = INI_IS_TRUE(value);
    } else if (INI_NAME_MATCH("lab_pinch")) {
        config->lab.pinch = INI_IS_TRUE(value);
    } else if (INI_NAME_MATCH("lab_pad_scale")) {
        set_int(&config->lab.pad_scale, value);
        if (config->lab.pad_scale < 0 || config->lab.pad_scale > 2) config->lab.pad_scale = 1;
    } else if (INI_NAME_MATCH("lab_pad_alpha")) {
        set_int(&config->lab.pad_alpha, value);
        if (config->lab.pad_alpha < 0 || config->lab.pad_alpha > 2) config->lab.pad_alpha = 1;
    } else if (INI_NAME_MATCH("lab_pad_top")) {
        config->lab.pad_top = INI_IS_TRUE(value);
    } else if (INI_NAME_MATCH("lab_menu_mode")) {
        set_int(&config->lab.menu_mode, value);
        if (config->lab.menu_mode < 0 || config->lab.menu_mode > 3) config->lab.menu_mode = 2;
    } else if (INI_NAME_MATCH("lab_page_cache")) {
        set_int(&config->lab.page_cache, value);
        if (config->lab.page_cache < 0 || config->lab.page_cache > 3) config->lab.page_cache = 1;
    } else if (INI_NAME_MATCH("lab_instant_dropdown")) {
        config->lab.instant_dropdown = INI_IS_TRUE(value);
    } else if (INI_NAME_MATCH("lab_stall_recovery")) {
        config->lab.stall_recovery = INI_IS_TRUE(value);
    } else if (INI_NAME_MATCH("lab_no_scroll_anim")) {
        config->lab.no_scroll_anim = INI_IS_TRUE(value);
    } else if (INI_NAME_MATCH("lab_reduce_text")) {
        config->lab.reduce_text = INI_IS_TRUE(value);
    } else if (INI_NAME_MATCH("lab_dynamic_poll")) {
        config->lab.dynamic_poll = INI_IS_TRUE(value);
    } else if (INI_NAME_MATCH("lab_merge_updates")) {
        config->lab.merge_updates = INI_IS_TRUE(value);
    } else if (INI_NAME_MATCH("lab_lightweight")) {
        config->lab.lightweight = INI_IS_TRUE(value);
    } else if (INI_NAME_MATCH("lab_ui_diagnostics")) {
        config->lab.ui_diagnostics = INI_IS_TRUE(value);
    } else if (INI_NAME_MATCH("lab_ui_overlay")) {
        config->lab.ui_overlay = INI_IS_TRUE(value);
    } else if (INI_NAME_MATCH("lab_sidebar")) {
        config->lab.sidebar = INI_IS_TRUE(value);
    } else if (INI_NAME_MATCH("lab_compact")) {
        config->lab.compact = INI_IS_TRUE(value);
    } else if (INI_NAME_MATCH("lab_recents")) {
        config->lab.recents = INI_IS_TRUE(value);
    } else if (INI_NAME_MATCH("lab_profile")) {
        set_int(&config->lab.profile, value);
        if (config->lab.profile < 0 || config->lab.profile > 4) config->lab.profile = 0;
    } else if (INI_NAME_MATCH("lab_remember")) {
        set_int(&config->lab.remember, value);
        if (config->lab.remember < 0 || config->lab.remember > 2) config->lab.remember = 0;
    } else if (INI_NAME_MATCH("lab_quick")) {
        config->lab.quick = INI_IS_TRUE(value);
    } else if (INI_NAME_MATCH("lab_queued_video")) {
        config->lab.queued_video = INI_IS_TRUE(value);
        if (config->lab.queued_video && !config->lab.engine) config->lab.engine = 1;
    } else if (INI_NAME_MATCH("lab_pin_stats")) {
        config->lab.pin_stats = INI_IS_TRUE(value);
    } else if (INI_NAME_MATCH("lab_fast_ui")) {
        config->lab.fast_ui = INI_IS_TRUE(value);
    } else if (INI_NAME_MATCH("lab_idr_limit")) {
        config->lab.idr_limit = INI_IS_TRUE(value);
    } else if (INI_NAME_MATCH("lab_unique_frames")) {
        config->lab.unique_frames = INI_IS_TRUE(value);
    } else if (INI_NAME_MATCH("lab_resume")) {
        config->lab.resume = INI_IS_TRUE(value);
    } else if (INI_NAME_MATCH("lab_bitrate")) {
        config->lab.bitrate = INI_IS_TRUE(value);
    } else if (INI_NAME_MATCH("lab_bench")) {
        config->lab.bench = INI_IS_TRUE(value);
    } else if (INI_NAME_MATCH("lab_history")) {
        config->lab.history = INI_IS_TRUE(value);
    } else if (INI_NAME_MATCH("lab_idle_stream")) {
        config->lab.idle_stream = INI_IS_TRUE(value);
    } else if (INI_NAME_MATCH("lab_trace")) {
        config->lab.trace = INI_IS_TRUE(value);
    } else if (INI_NAME_MATCH("lab_catchup")) {
        config->lab.catchup = INI_IS_TRUE(value);
    } else if (INI_NAME_MATCH("lab_quiet_cpu")) {
        config->lab.quiet_cpu = INI_IS_TRUE(value);
    } else if (INI_NAME_MATCH("lab_auto_engine")) {
        config->lab.auto_engine = INI_IS_TRUE(value);
    } else if (INI_NAME_MATCH("lab_rust_drain")) {
        config->lab.rust_drain = INI_IS_TRUE(value);
    } else if (INI_NAME_MATCH("lab_smart_rate")) {
        config->lab.smart_rate = INI_IS_TRUE(value);
    } else if (INI_NAME_MATCH("lab_fec_drain")) {
        config->lab.fec_drain = INI_IS_TRUE(value);
    } else if (INI_NAME_MATCH("lab_burst_guard")) {
        config->lab.burst_guard = INI_IS_TRUE(value);
    } else if (INI_NAME_MATCH("lab_burst_pace")) {
        config->lab.burst_pace = INI_IS_TRUE(value);
    } else if (INI_NAME_MATCH("lab_host_timing")) {
        config->lab.host_timing = INI_IS_TRUE(value);
    } else if (INI_NAME_MATCH("lab_fec_advice")) {
        config->lab.fec_advice = INI_IS_TRUE(value);
    } else if (INI_NAME_MATCH("lab_fast_keyframe")) {
        config->lab.fast_keyframe = INI_IS_TRUE(value);
    } else if (INI_NAME_MATCH("lab_jitter_buffer")) {
        config->lab.jitter_buffer = INI_IS_TRUE(value);
    } else if (INI_NAME_MATCH("lab_pacing")) {
        config->lab.pacing = INI_IS_TRUE(value);
    } else if (INI_NAME_MATCH("lab_system")) {
        config->lab.system = INI_IS_TRUE(value);
    } else if (INI_NAME_MATCH("syskey_capture")) {
        config->syskey_capture = INI_IS_TRUE(value);
    } else if (INI_FULL_MATCH("video", "decoder")) {
        set_string(&config->decoder, value);
    } else if (INI_FULL_MATCH("audio", "backend")) {
        set_string(&config->audio_backend, value);
    } else if (INI_FULL_MATCH("audio", "device")) {
        set_string(&config->audio_device, value);
    } else if (INI_NAME_MATCH("language")) {
        set_string(&config->language, value);
    } else if (INI_NAME_MATCH("fullscreen")) {
#if FEATURE_FORCE_FULLSCREEN
        config->fullscreen = true;
#else
        config->fullscreen = INI_IS_TRUE(value);
#endif
    } else if (INI_NAME_MATCH("debug_level")) {
        set_int(&config->debug_level, value);
    } else if (INI_FULL_MATCH("window", "x")) {
        set_int(&config->window_state.x, value);
    } else if (INI_FULL_MATCH("window", "y")) {
        set_int(&config->window_state.y, value);
    } else if (INI_FULL_MATCH("window", "width")) {
        set_int(&config->window_state.w, value);
    } else if (INI_FULL_MATCH("window", "height")) {
        set_int(&config->window_state.h, value);
    }
    return 1;
}

static void set_string(char **field, const char *value) {
    free_nullable(*field);
    *field = value != NULL ? strdup(value) : NULL;
}

static void set_int(int *field, const char *value) {
    if (value == NULL) {
        *field = 0;
        return;
    }
    errno = 0;
    int val = (int) strtol(value, NULL, 10);
    if (errno != 0) {
        *field = 0;
        return;
    }
    *field = val;
}
