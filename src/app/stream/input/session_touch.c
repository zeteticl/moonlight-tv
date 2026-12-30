#include "stream/input/session_input.h"
#include "stream/session_priv.h"

void stream_input_cancel_touch(stream_input_t *input) {
#ifdef TARGET_WEBOS
    for (int i = 0; i < SCREEN_CONTACTS; ++i) {
        if (!input->screen.slots[i].down) continue;
        if (LiGetHostFeatureFlags() & LI_FF_PEN_TOUCH_EVENTS) {
            LiSendTouchEvent(LI_TOUCH_EVENT_CANCEL_ALL, 0, 0, 0, 0, 0, 0, LI_ROT_UNKNOWN);
        } else {
            LiSendMouseButtonEvent(BUTTON_ACTION_RELEASE, BUTTON_LEFT);
        }
        break;
    }
    input->screen = (screen_touch_t){0};
#else
    (void)input;
#endif
}

void stream_input_handle_touch(stream_input_t *input, const SDL_TouchFingerEvent *event) {
    if (input->view_only) {
        return;
    }
    uint8_t type;
    switch (event->type) {
        case SDL_FINGERDOWN:
            type = LI_TOUCH_EVENT_DOWN;
            break;
        case SDL_FINGERUP:
            type = LI_TOUCH_EVENT_UP;
            break;
        case SDL_FINGERMOTION:
            type = LI_TOUCH_EVENT_MOVE;
            break;
        default:
            return;
    }
#ifdef TARGET_WEBOS
    bool native = (LiGetHostFeatureFlags() & LI_FF_PEN_TOUCH_EVENTS) != 0;
    int w = input->session->display_width, h = input->session->display_height;
    if (!native && (w <= 0 || h <= 0)) {
        stream_input_cancel_touch(input);
        return;
    }
    screen_action_t action = type == LI_TOUCH_EVENT_DOWN ? SCREEN_DOWN :
                             type == LI_TOUCH_EVENT_UP ? SCREEN_UP : SCREEN_MOVE;
    int id = screen_contact(&input->screen, native ? SCREEN_CONTACTS : 1, event->touchId, event->fingerId, action);
    if (id < 0) return;
    if (native) {
        LiSendTouchEvent(type, (uint32_t)id, screen_normal(event->x), screen_normal(event->y),
                         screen_normal(event->pressure), 0, 0, LI_ROT_UNKNOWN);
    } else {
        LiSendMousePositionEvent((short)screen_pixel(event->x, w), (short)screen_pixel(event->y, h),
                                 (short)w, (short)h);
        if (action != SCREEN_MOVE)
            LiSendMouseButtonEvent(action == SCREEN_DOWN ? BUTTON_ACTION_PRESS : BUTTON_ACTION_RELEASE, BUTTON_LEFT);
    }
#else
    LiSendTouchEvent(type, event->fingerId, event->x, event->y, event->pressure, 0, 0, 0);
#endif
}