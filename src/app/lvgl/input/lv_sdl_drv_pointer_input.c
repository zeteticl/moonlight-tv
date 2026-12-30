#include "lvgl/lv_sdl_drv_input.h"
#include "lvgl/lv_disp_drv_app.h"

#include "app.h"

#include <SDL.h>
#include "ui/root.h"
#include "logging.h"

#include "lvgl.h"
#include "stream/session.h"
#include "stream/session_events.h"

static void indev_pointer_read(lv_indev_drv_t *drv, lv_indev_data_t *data);

int lv_sdl_init_pointer(lv_indev_drv_t *drv, app_ui_input_t *input) {
    lv_indev_drv_init(drv);
    drv->user_data = input;
    drv->type = LV_INDEV_TYPE_POINTER;
    drv->read_cb = indev_pointer_read;
    return 0;
}

static void indev_pointer_read(lv_indev_drv_t *drv, lv_indev_data_t *data) {
    app_ui_input_t *input = drv->user_data;
    app_t *app = input->ui->app;
    SDL_Event e;
    data->point = input->pointer_point;
    data->state = input->pointer_state;
    data->continue_reading = false;
#ifdef TARGET_WEBOS
    if (input->screen_pending) {
        if (SDL_PeepEvents(&e, 1, SDL_GETEVENT, SDL_FINGERDOWN, SDL_FINGERMOTION) > 0) {
            data->continue_reading = true;
            screen_action_t action = e.type == SDL_FINGERDOWN ? SCREEN_DOWN :
                                     e.type == SDL_FINGERUP ? SCREEN_UP : SCREEN_MOVE;
            if (screen_contact(&input->screen, 1, e.tfinger.touchId, e.tfinger.fingerId, action) < 0) return;
            if (action == SCREEN_DOWN && !app->session) ui_timing_start(&menu_timing, e.tfinger.timestamp);
            lv_disp_t *disp = input->ui->disp;
            input->pointer_point = data->point = (lv_point_t){
                .x = screen_pixel(e.tfinger.x, lv_disp_get_hor_res(disp)),
                .y = screen_pixel(e.tfinger.y, lv_disp_get_ver_res(disp))
            };
            input->pointer_state = data->state = action == SCREEN_UP ? LV_INDEV_STATE_RELEASED : LV_INDEV_STATE_PRESSED;
            ui_set_input_mode(input, UI_INPUT_MODE_MOUSE);
            if (disp->refr_timer) lv_timer_ready(disp->refr_timer);
            return;
        }
        input->screen_pending = false;
    }
#endif
    data->continue_reading = SDL_PeepEvents(&e, 1, SDL_GETEVENT, SDL_MOUSEMOTION, SDL_MOUSEBUTTONUP) > 0;
    if (!data->continue_reading) return;
#ifdef TARGET_WEBOS
    Uint32 which = e.type == SDL_MOUSEMOTION ? e.motion.which : e.button.which;
    if (which == SDL_TOUCH_MOUSEID || input->screen.slots[0].down) return;
#endif
    if (e.type == SDL_MOUSEMOTION) {
        if (app->session != NULL) {
            session_handle_input_event(app->session, &e);
        }
        input->pointer_state = data->state = e.motion.state;
        input->pointer_point = data->point = (lv_point_t) {.x = e.motion.x, .y = e.motion.y};
    } else {
        if (app->session != NULL) {
            session_handle_input_event(app->session, &e);
        }
        input->pointer_state = data->state = e.button.state;
        input->pointer_point = data->point = (lv_point_t) {.x = e.button.x, .y = e.button.y};
        ui_set_input_mode(input, UI_INPUT_MODE_MOUSE);
    }
}