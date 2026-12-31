#include <stdbool.h>
#include <SDL.h>
#include <assert.h>
#include "lvgl/lv_sdl_drv_input.h"
#include "lvgl/lv_disp_drv_app.h"
#include "lvgl/menu_schedule.h"
#include "lvgl/menu_runtime.h"

lab_options_t *menu_trial;
#include "lvgl/util/lv_app_utils.h"

#include "app.h"
#include "config.h"

#include "logging.h"
#include "logging_ext_sdl.h"
#include "logging_ext_ss4s.h"
#include "backend/backend_root.h"
#include "stream/session.h"
#include "ui/root.h"
#include "util/bus.h"
#include "util/user_event.h"
#include "util/i18n.h"

#include "ss4s_modules.h"
#include "ss4s.h"
#include "stream/session_events.h"
#include "ui/fatal_error.h"
#include "app_error.h"
#include "app_session.h"
#include "stream/embed_wrapper.h"

PCONFIGURATION app_configuration = NULL;

static void quit_confirm_cb(lv_event_t *e);

static void libs_init(app_t *app, int argc, char *argv[]);

app_t *global = NULL;


int app_init(app_t *app, app_settings_loader *settings_loader, int argc, char *argv[]) {
    assert(settings_loader != NULL);
    memset(app, 0, sizeof(*app));
    commons_logging_init("moonlight");
    SDL_LogSetOutputFunction(commons_sdl_log, NULL);
    SDL_SetAssertionHandler(app_assertion_handler_abort, NULL);
    SDL_Init(0);
    commons_log_info("APP", "Start Moonlight. Version %s", APP_VERSION);
    settings_loader(&app->settings);
    app->main_thread_id = SDL_ThreadID();
    app->running = true;
    app->focused = false;
#if FEATURE_EMBEDDED_SHELL
    app->embed_version.major = -1;
#endif
    app_configuration = &app->settings;
    if (os_info_get(&app->os_info) == 0) {
        char *info_str = os_info_str(&app->os_info);
        commons_log_info("APP", "System: %s", info_str);
        free(info_str);
    }
    libs_init(app, argc, argv);

    app_init_locale();
    backend_init(&app->backend, app);

#if TARGET_WEBOS
    // Consume real webOS touch once. Prevent SDL from generating a second
    // click and avoid converting a Magic Remote click back into a finger.
    SDL_SetHint(SDL_HINT_TOUCH_MOUSE_EVENTS, "0");
    SDL_SetHint(SDL_HINT_MOUSE_TOUCH_EVENTS, "0");
    SDL_SetHint(SDL_HINT_WEBOS_ACCESS_POLICY_KEYS_BACK, "true");
    SDL_SetHint(SDL_HINT_WEBOS_ACCESS_POLICY_KEYS_EXIT, "true");
    SDL_SetHint(SDL_HINT_WEBOS_CURSOR_SLEEP_TIME, "5000");
    SDL_SetHint(SDL_HINT_WEBOS_CURSOR_FREQUENCY, "60");
    SDL_SetHint(SDL_HINT_WEBOS_CURSOR_CALIBRATION_DISABLE, "true");
    SDL_SetHint(SDL_HINT_WEBOS_HIDAPI_IGNORE_BLUETOOTH_DEVICES, "0x057e/0x0000");
    // webOS 25 and later open the LG Gaming Portal from the gamepad View button; it is never wanted here.
    // The policy also blocks Quick Settings and Input, so keep it off where the Portal does not exist.
    if (app->os_info.version.major >= 10) {
        SDL_SetHint(SDL_HINT_WEBOS_ACCESS_POLICY_KEYACTION_LAUNCH_APP, "false");
    }
    if (app->settings.syskey_capture) {
        SDL_SetHint(SDL_HINT_WEBOS_ACCESS_POLICY_KEYS_HOME, "true");
        // webOS 8 and later gate the keyboard super key behind its own policy, see
        // https://github.com/webosbrew/SDL-webOS/blob/release-2.30.12-webos.6/include/SDL_hints.h#L2733-L2737
        SDL_SetHint(SDL_HINT_WEBOS_ACCESS_POLICY_KEYS_META, "true");
        SDL_SetHint(SDL_HINT_WEBOS_ACCESS_POLICY_RIBBON, "false");
    }
#else
    if (app->settings.syskey_capture) {
        SDL_SetHint(SDL_HINT_GRAB_KEYBOARD, "1");
    }
#endif
    // DO not init video subsystem before NDL/LGNC initialization
    if (SDL_InitSubSystem(SDL_INIT_VIDEO) < 0) {
        commons_log_fatal("APP", "Failed to initialize SDL video subsystem: %s", SDL_GetError());
        return -1;
    }
    // This will occupy SDL_USEREVENT
    SDL_RegisterEvents(1);
    commons_log_info("APP", "UI locale: %s (%s)", i18n_locale(), locstr("[Localized Language]"));

    app_input_init(&app->input, app);

    app_ui_init(&app->ui, app);

    global = app;

    SS4S_PostInit(argc, argv);
    return 0;
}

void app_deinit(app_t *app) {
    app_bus_drain();
    app_session_destroy(app);
    app_ui_close(&app->ui);
    app_ui_deinit(&app->ui);
    app_set_keep_awake(app, false);
    app_input_deinit(&app->input);

    SDL_QuitSubSystem(SDL_INIT_VIDEO);

    backend_destroy(&app->backend);

    settings_save(&app->settings);
    settings_clear(&app->settings);
    free(app->settings.conf_dir);

#if FEATURE_INPUT_LIBCEC
    cec_sdl_deinit(&app->cec);
#endif
    SS4S_Quit();

    SS4S_ModulesListClear(&app->ss4s.modules);
    os_info_clear(&app->os_info);

    _lv_draw_mask_cleanup();

    SDL_Quit();

    commons_logging_deinit();
}

// Only SDL_FilterEvents on the main thread touches this timestamp.
static uint32_t last_stream_input;
void app_run_loop(app_t *app) {
    uint32_t start = SDL_GetTicks();
    app_process_events(app);
    lab_options_t *opts=menu_current();
    lv_app_batch_begin(!app->session && opts->merge_updates,
                       !app->session && (opts->ui_diagnostics || opts->ui_overlay || menu_trial));
    lv_task_handler();
    lv_app_batch_end();
    uint32_t age = app->ui.disp ? lv_disp_get_inactive_time(app->ui.disp) : UINT32_MAX;
    opts=menu_current(); // A timer may have ended the trial.
    uint32_t now = SDL_GetTicks();
    if (!app->session) last_stream_input = now;
    SDL_Delay(app->session ? stream_poll_ms(opts->idle_stream,opts->quiet_cpu,now-last_stream_input,now-start)
                           : menu_wait_ms(opts->menu_mode, !opts->dynamic_poll, age, now-start));
}

static void cancel_screen_input(app_t *app) {
#ifdef TARGET_WEBOS
    menu_timing.pending = false;
    if (app->session) session_cancel_screen_touch(app->session);
    if (app_ui_is_opened(&app->ui)) {
        app_ui_input_t *input = &app->ui.input;
        if (input->screen.slots[0].down) {
            input->screen = (screen_touch_t){0};
            input->pointer_state = LV_INDEV_STATE_RELEASED;
            if (input->pointer.indev) lv_indev_reset(input->pointer.indev, NULL);
        }
    }
#else
    (void)app;
#endif
}

static int app_event_filter(void *userdata, SDL_Event *event) {
    app_t *app = userdata;
    switch (event->type) {
        case SDL_APP_WILLENTERBACKGROUND: {
            cancel_screen_input(app);
            // Interrupt streaming because app will go to background
            if (app_ui_is_opened(&app->ui) && app->session != NULL) {
                session_interrupt(app->session, false, STREAMING_INTERRUPT_BACKGROUND);
            }
            break;
        }
        case SDL_APP_DIDENTERFOREGROUND: {
            lv_obj_invalidate(lv_scr_act());
            break;
        }
        case SDL_WINDOWEVENT: {
            switch (event->window.event) {
                case SDL_WINDOWEVENT_FOCUS_GAINED:
                    app->focused = true;
                    break;
                case SDL_WINDOWEVENT_FOCUS_LOST:
                    cancel_screen_input(app);
                    commons_log_debug("SDL", "Window event SDL_WINDOWEVENT_FOCUS_LOST");
#if !FEATURE_FORCE_FULLSCREEN
                    if (app_configuration->fullscreen && app_ui_is_opened(&app->ui) && app->session != NULL) {
                        // Interrupt streaming because app will go to background
                        session_interrupt(app->session, false, STREAMING_INTERRUPT_BACKGROUND);
                    }
#endif
                    app->focused = false;
                    break;
                case SDL_WINDOWEVENT_SIZE_CHANGED:
                    lv_app_display_resize(lv_disp_get_default(), event->window.data1, event->window.data2);
                    ui_display_size(&app->ui, (int) event->window.data1, (int) event->window.data2);
                    bus_pushevent(USER_SIZE_CHANGED, NULL, NULL);
                    break;
                case SDL_WINDOWEVENT_HIDDEN:
                    commons_log_debug("SDL", "Window event SDL_WINDOWEVENT_HIDDEN");
                    if (app_configuration->fullscreen && app_ui_is_opened(&app->ui) && app->session != NULL) {
                        // Interrupt streaming because app will go to background
                        session_interrupt(app->session, false, STREAMING_INTERRUPT_BACKGROUND);
                    }
                    break;
                case SDL_WINDOWEVENT_EXPOSED: {
                    lv_obj_invalidate(lv_scr_act());
                    break;
                }
                case SDL_WINDOWEVENT_CLOSE: {
                    if (app_ui_is_opened(&app->ui)) {
                        app_request_exit();
                    }
                    break;
                }
                default:
                    break;
            }
            break;
        }
        case SDL_USEREVENT: {
            if (event->user.code == BUS_INT_EVENT_ACTION) {
                bus_actionfunc actionfn = event->user.data1;
                actionfn(event->user.data2);
            } else if (event->user.code == USER_INPUT_CONTROLLERDB_UPDATED) {
                app_input_handle_event(&app->input, event);
            } else {
                bool handled = backend_dispatch_userevent(&app->backend, event->user.code, event->user.data1,
                                                          event->user.data2);
                handled = handled || ui_dispatch_userevent(app, event->user.code, event->user.data1, event->user.data2);
                if (!handled) {
                    if (event->user.code & USER_EVENT_FLAG_FREE_DATA1 && event->user.data1 != NULL) {
                        free(event->user.data1);
                    }
                    if (event->user.code & USER_EVENT_FLAG_FREE_DATA2 && event->user.data2 != NULL) {
                        free(event->user.data2);
                    }
                }
            }
            break;
        }
        case SDL_QUIT: {
            app_request_exit();
            break;
        }
        case SDL_JOYDEVICEADDED:
        case SDL_JOYDEVICEREMOVED:
        case SDL_CONTROLLERDEVICEADDED:
        case SDL_CONTROLLERDEVICEREMOVED:
        case SDL_CONTROLLERDEVICEREMAPPED: {
            app_input_handle_event(&app->input, event);
            if (app->session != NULL) {
                session_handle_input_event(app->session, event);
                return 0;
            }
            break;
        }
        case SDL_KEYDOWN:
        case SDL_KEYUP:
        case SDL_MOUSEMOTION:
        case SDL_MOUSEBUTTONDOWN:
        case SDL_MOUSEBUTTONUP:
        case SDL_MOUSEWHEEL:
        case SDL_CONTROLLERAXISMOTION:
        case SDL_CONTROLLERBUTTONDOWN:
        case SDL_CONTROLLERBUTTONUP:
        case SDL_CONTROLLERTOUCHPADDOWN:
        case SDL_CONTROLLERTOUCHPADMOTION:
        case SDL_CONTROLLERTOUCHPADUP:
        case SDL_CONTROLLERSENSORUPDATE:
        case SDL_TEXTINPUT: {
            if (app->session) last_stream_input = SDL_GetTicks();
            if (!app_ui_is_opened(&app->ui) && app->session != NULL) {
                session_handle_input_event(app->session, event);
                return 0;
            }
            return 1;
        }
        case SDL_FINGERDOWN:
        case SDL_FINGERUP:
        case SDL_FINGERMOTION: {
            if (app->session) last_stream_input = SDL_GetTicks();
#ifdef TARGET_WEBOS
            if (event->tfinger.touchId == SDL_MOUSE_TOUCHID) return 0;
            if (app->session && session_handle_input_event(app->session, event)) return 0;
            if (!app_ui_is_opened(&app->ui)) return 0;
            // The LVGL pointer reader consumes the queued finger event, including
            // during a stream when the overlay owns input. Preserve finger event order.
            app->ui.input.screen_pending = true;
            if (app->ui.input.pointer.indev) lv_timer_ready(app->ui.input.pointer.drv.read_timer);
            return 1;
#else
            if (app->session != NULL) session_handle_input_event(app->session, event);
            return 0;
#endif
        }
        default:
            if (event->type == USER_REMOTEBUTTONEVENT) {
                return 1;
            }
            return 0;
    }
    return 0;
}

void app_process_events(app_t *app) {
    SDL_PumpEvents();
    // Grabbed hardware mice bypass SDL_MOUSEMOTION.
    if (app_text_input_state_update(&app->ui.input) && app->session && session_has_input(app->session)) {
        session_screen_keyboard_closed(app->session);
    }
    SDL_FilterEvents(app_event_filter, app);
    if (app->session != NULL) {
        session_update_connection_notice(app->session);
        session_update_touchpad_tap_hold(app->session);
    }
}

void app_quit_confirm() {
    static const char *btn_txts[] = {translatable("Cancel"), translatable("OK"), ""};
    lv_obj_t *mbox = lv_msgbox_create_i18n(NULL, NULL, locstr("Quit Moonlight?"), btn_txts, false);
    lv_obj_add_event_cb(mbox, quit_confirm_cb, LV_EVENT_VALUE_CHANGED, NULL);
    lv_obj_center(mbox);
}

void app_request_exit() {
    global->running = false;
}

bool app_is_running() {
    return global->running;
}

bool app_is_decoder_valid(app_t *app) {
    return app->ss4s.selection.video_module != NULL && app->ss4s.selection.audio_module != NULL;
}

#if FEATURE_EMBEDDED_SHELL
bool app_has_embedded(app_t *app) {
    return version_info_valid(&app->embed_version);
}

bool app_decoder_or_embedded_present(app_t *app) {
    return app_is_decoder_valid(app) || app_has_embedded(app);
}
#endif

static void libs_init(app_t *app, int argc, char *argv[]) {
    SS4S_SetLoggingFunction(commons_ss4s_logf);
    int errno;
    if ((errno = SS4S_ModulesList(&app->ss4s.modules, &app->os_info)) != 0) {
        commons_log_error("SS4S", "Can't load modules list: %s", strerror(errno));
    }
    SS4S_ModulePreferences module_preferences = {
            .audio_module = app_configuration->audio_backend,
            .video_module = app_configuration->decoder,
    };
    SS4S_ModulesSelect(&app->ss4s.modules, &module_preferences, &app->ss4s.selection, true);
    commons_log_info("APP", "Video module: %s (requested %s)", SS4S_ModuleInfoGetName(app->ss4s.selection.video_module),
                     module_preferences.video_module);
    commons_log_info("APP", "Audio module: %s (requested %s)", SS4S_ModuleInfoGetName(app->ss4s.selection.audio_module),
                     module_preferences.audio_module);

#if FEATURE_EMBEDDED_SHELL
    if (!app_is_decoder_valid(app)) {
        // Check if moonlight-embedded is installed
        if (embed_check_version(&app->embed_version) == 0) {
            char *embed_version_str = version_info_str(&app->embed_version);
            commons_log_info("APP", "Moonlight Embedded version: %s", embed_version_str);
            free(embed_version_str);
        }
    }
#endif

    SS4S_Config ss4s_config = {
            .audioDriver = SS4S_ModuleInfoGetId(app->ss4s.selection.audio_module),
            .videoDriver = SS4S_ModuleInfoGetId(app->ss4s.selection.video_module),
    };
    SS4S_Init(argc, argv, &ss4s_config);

    SS4S_GetAudioCapabilitiesByCodecs(&app->ss4s.audio_cap, SS4S_AUDIO_PCM_S16LE | SS4S_AUDIO_OPUS);
    SS4S_GetVideoCapabilities(&app->ss4s.video_cap);


#if FEATURE_INPUT_LIBCEC
    cec_sdl_init(&app->cec, "Moonlight");
#endif
}

static void quit_confirm_cb(lv_event_t *e) {
    lv_obj_t *mbox = lv_event_get_current_target(e);
    if (lv_msgbox_get_active_btn(mbox) == 1) {
        app_request_exit();
    } else {
        lv_msgbox_close_async(mbox);
    }
}