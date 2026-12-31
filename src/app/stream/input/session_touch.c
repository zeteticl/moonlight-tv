#include "stream/input/session_input.h"
#include "stream/session_priv.h"

#ifdef TARGET_WEBOS
static void pad_send(stream_input_t *input, bool cancel) {
    session_t *s = input->session;
    lab_gesture_t *g = &input->gesture;
    short mask = app_input_gamepads_mask(input->input);
    if ((mask & 1) || input->view_only) {
        g->pad_active = false;
        return;
    }
    static const int flags[]={UP_FLAG,RIGHT_FLAG,DOWN_FLAG,LEFT_FLAG,Y_FLAG,B_FLAG,A_FLAG,X_FLAG};
    int buttons=0;
    for (int i=0; !cancel && i<SCREEN_CONTACTS; ++i) {
        if (!input->screen.slots[i].down) continue;
        int w=s->display_width,h=s->display_height;
        int key=lab_pad_hit(screen_pixel(g->x[i],w),screen_pixel(g->y[i],h),w,h,
                            s->lab.pad_scale,s->lab.pad_top);
        if (key == 8) g->menu = true;
        if (key >= 0 && key < 8) buttons |= flags[key];
    }
    if (buttons || g->pad_active) LiSendMultiControllerEvent(0,mask|1,buttons,0,0,0,0,0,0);
    g->pad_active = buttons != 0;
}

static void click_mouse(int button) {
    LiSendMouseButtonEvent(BUTTON_ACTION_PRESS,button);
    LiSendMouseButtonEvent(BUTTON_ACTION_RELEASE,button);
}

static void trackpad(stream_input_t *input, int id, screen_action_t action, float x, float y) {
    lab_gesture_t *g=&input->gesture;
    session_t *s=input->session;
    uint32_t now=SDL_GetTicks();
    float dx=x-g->x[id], dy=y-g->y[id];
    g->x[id]=x;
    g->y[id]=y;
    if (action==SCREEN_DOWN) {
        if (!g->fingers) {
            *g=(lab_gesture_t){.began=now,.start_x=x,.start_y=y};
            g->x[id]=x;
            g->y[id]=y;
        }
        if (++g->fingers > g->max_fingers) g->max_fingers=g->fingers;
        if (g->fingers > 1 && g->drag) {
            LiSendMouseButtonEvent(BUTTON_ACTION_RELEASE,BUTTON_LEFT);
            g->drag=false;
        }
        if (g->fingers == 2) {
            float a=g->x[0]-g->x[1], b=g->y[0]-g->y[1];
            g->span=SDL_sqrtf(a*a+b*b);
        }
        if (g->fingers==3 && s->lab.gestures) g->menu=g->consumed=true;
        return;
    }
    uint32_t age=now-g->began;
    if (action==SCREEN_UP) {
        if (!g->fingers || --g->fingers) return;
        if (g->drag) LiSendMouseButtonEvent(BUTTON_ACTION_RELEASE,BUTTON_LEFT);
        else if (!g->consumed && !g->moved && g->max_fingers <= 2) {
            if (g->max_fingers==1) click_mouse(age>=450 && s->lab.gestures ? BUTTON_RIGHT : BUTTON_LEFT);
            else if (s->lab.gestures) {
                if (age>=600) g->keyboard=true;
                else click_mouse(BUTTON_RIGHT);
            }
        }
        g->drag=false;
        return;
    }
    if (g->consumed) return;
    if (g->max_fingers==1) {
        if (s->lab.gestures && g->start_x<0.035f && !g->drag) {
            if (x-g->start_x>0.10f) g->menu=g->consumed=true;
            return;
        }
        if (!g->moved && SDL_fabsf(x-g->start_x)+SDL_fabsf(y-g->start_y)<0.008f) return;
        if (!g->moved && age>=300 && s->lab.gestures) {
            LiSendMouseButtonEvent(BUTTON_ACTION_PRESS,BUTTON_LEFT);
            g->drag=true;
        }
        g->moved=true;
        float gain=s->config.touchpad_speed/100.f;
        if (gain < .25f || gain > 2.f) gain=1.f;
        LiSendMouseMoveEvent((short)(dx*1800*gain),(short)(dy*1080*gain));
    } else if (g->fingers==2 && g->max_fingers==2 && s->lab.gestures) {
        float a=g->x[0]-g->x[1], b=g->y[0]-g->y[1];
        float span=SDL_sqrtf(a*a+b*b);
        if (s->lab.pinch && SDL_fabsf(span-g->span)>.055f) {
            LiSendKeyboardEvent((short)0x80A2,KEY_ACTION_DOWN,MODIFIER_CTRL);
            LiSendHighResScrollEvent(span>g->span ? 120 : -120);
            LiSendKeyboardEvent((short)0x80A2,KEY_ACTION_UP,0);
            g->moved=g->zoom=true;
            g->span=span;
        } else if (!g->zoom) {
            g->scroll+=dy*1100;
            if (SDL_fabsf(g->scroll)>15) {
                LiSendHighResScrollEvent((short)(g->scroll*(s->config.touchpad_natural_scroll ? 1 : -1)));
                g->scroll=0;
                g->moved=true;
            }
        }
    }
}
#endif

void stream_input_cancel_touch(stream_input_t *input) {
#ifdef TARGET_WEBOS
    if (input->session->lab.touch >= 2) {
        if (input->gesture.drag) LiSendMouseButtonEvent(BUTTON_ACTION_RELEASE,BUTTON_LEFT);
        if (input->gesture.pad_active) pad_send(input,true);
        input->gesture=(lab_gesture_t){0};
        input->screen=(screen_touch_t){0};
        return;
    }
    for (int i = 0; i < SCREEN_CONTACTS; ++i) {
        if (!input->screen.slots[i].down) continue;
        if (!input->session->lab.touch && (LiGetHostFeatureFlags() & LI_FF_PEN_TOUCH_EVENTS)) {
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
    int mode=input->session->lab.touch;
    bool native = !mode && (LiGetHostFeatureFlags() & LI_FF_PEN_TOUCH_EVENTS) != 0;
    int w = input->session->display_width, h = input->session->display_height;
    if (!native && (w <= 0 || h <= 0)) {
        stream_input_cancel_touch(input);
        return;
    }
    screen_action_t action = type == LI_TOUCH_EVENT_DOWN ? SCREEN_DOWN :
                             type == LI_TOUCH_EVENT_UP ? SCREEN_UP : SCREEN_MOVE;
    int id = screen_contact(&input->screen, (native || mode>=2) ? SCREEN_CONTACTS : 1, event->touchId, event->fingerId, action);
    if (id < 0) return;
    if (mode==2) {
        trackpad(input,id,action,screen_normal(event->x),screen_normal(event->y));
    } else if (mode==3) {
        input->gesture.x[id]=screen_normal(event->x);
        input->gesture.y[id]=screen_normal(event->y);
        pad_send(input,false);
    } else if (native) {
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