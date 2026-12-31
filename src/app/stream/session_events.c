#include "session_events.h"
#include "session_priv.h"
#include "app.h"
#include "input/lab_motion.h"
#include "ui/streaming/streaming.controller.h"


// The UI and the stream worker serialize the last neutral packet with the
// final motion update. No timer survives the stream or writes to another PC.
void session_stop_sweep(session_t *s, bool cancel) {
    if (!s || !(s->lab.sweep_left || s->lab.sweep_right)) return;
    SDL_LockMutex(s->mutex);
    if (cancel) SDL_AtomicSet(&s->sweep_cancelled,1);
    if (s->sweep_active) {
        LiSendMultiControllerEvent(0,s->sweep_mask,0,0,0,0,0,0,0);
        s->sweep_active=false;
    }
    SDL_UnlockMutex(s->mutex);
}

static void update_sweep(session_t *s) {
    lab_options_t *l=&s->lab;
    if (!l->auto_test || s->config.view_only || !(l->sweep_left || l->sweep_right) ||
        SDL_AtomicGet(&s->sweep_cancelled)) return;
    uint32_t start=(uint32_t)SDL_AtomicGet(&s->sample_start);
    if (!start || !session_has_input(s)) return;
    if (!s->app->focused || streaming_overlay_shown()) {
        session_stop_sweep(s,true);
        return;
    }
    uint32_t now=SDL_GetTicks();
    if (now-s->sweep_last<35) return;
    s->sweep_last=now;
    lab_axes_t a=lab_sweep(now-start,l->test_seconds,l->sweep_left,l->sweep_right,
                           l->sweep_strength,l->sweep_period,l->sweep_reverse);
    if (!a.left && !a.right) {
        session_stop_sweep(s,false);
        return;
    }
    app_gamepad_state_t *g=app_input_gamepad_state_by_index(&s->app->input,0);
    if (g && (g->buttons || g->leftTrigger || g->rightTrigger || abs(g->leftStickX)>6000 ||
              abs(g->leftStickY)>6000 || abs(g->rightStickX)>6000 || abs(g->rightStickY)>6000)) {
        session_stop_sweep(s,true);
        return;
    }
    SDL_LockMutex(s->mutex);
    if (s->state==STREAMING_STREAMING && !s->interrupted && !s->recover_pending &&
        !SDL_AtomicGet(&s->round_done) && !SDL_AtomicGet(&s->sweep_cancelled)) {
        s->sweep_mask=app_input_gamepads_mask(&s->app->input)|1;
        if (LiSendMultiControllerEvent(0,s->sweep_mask,0,0,0,a.left,0,a.right,0)==0) {
            s->sweep_active=true;
            SDL_AtomicSet(&s->sweep_sent,1);
        } else SDL_AtomicSet(&s->sweep_cancelled,1);
    }
    SDL_UnlockMutex(s->mutex);
    if (SDL_AtomicGet(&s->sweep_cancelled)) session_stop_sweep(s,true);
}

bool session_handle_input_event(session_t *session, const SDL_Event *event) {
    if (!session_accepting_input(session)) {
        return false;
    }
    stream_input_t *input = &session->input;
    if (session->lab.auto_test && (event->type==SDL_CONTROLLERBUTTONDOWN ||
        event->type==SDL_FINGERDOWN || event->type==SDL_CONTROLLERTOUCHPADDOWN ||
        event->type==SDL_JOYDEVICEADDED || event->type==SDL_JOYDEVICEREMOVED ||
        event->type==SDL_KEYDOWN || event->type==SDL_MOUSEBUTTONDOWN ||
        (event->type==SDL_CONTROLLERAXISMOTION && abs(event->caxis.value)>6000)))
        session_stop_sweep(session,true);
    switch (event->type) {
        case SDL_KEYDOWN:
        case SDL_KEYUP: {
            stream_input_handle_key(input, &event->key);
            break;
        }
        case SDL_CONTROLLERAXISMOTION: {
            stream_input_handle_caxis(input, &event->caxis);
            break;
        }
        case SDL_CONTROLLERBUTTONDOWN:
        case SDL_CONTROLLERBUTTONUP: {
            stream_input_handle_cbutton(input, &event->cbutton);
            break;
        }
        case SDL_CONTROLLERSENSORUPDATE: {
            stream_input_handle_csensor(input, &event->csensor);
            break;
        }
        case SDL_CONTROLLERTOUCHPADDOWN:
        case SDL_CONTROLLERTOUCHPADMOTION:
        case SDL_CONTROLLERTOUCHPADUP: {
            stream_input_handle_ctouchpad(input, &event->ctouchpad);
            break;
        }
        case SDL_JOYDEVICEADDED: {
            // The app opens the controller on this event, which can follow SDL_CONTROLLERDEVICEADDED.
            stream_input_handle_joy_added(input, &event->jdevice);
            break;
        }
        case SDL_MOUSEMOTION: {
            stream_input_handle_mmotion(input, &event->motion, false);
            break;
        }
        case SDL_MOUSEWHEEL: {
            if (!input->view_only && !input->no_sdl_mouse) {
                stream_input_handle_mwheel(input, &event->wheel);
            }
            break;
        }
        case SDL_MOUSEBUTTONDOWN:
        case SDL_MOUSEBUTTONUP: {
            if (!input->view_only && !input->no_sdl_mouse) {
                stream_input_handle_mbutton(input, &event->button);
            }
            break;
        }
        case SDL_TEXTINPUT: {
            stream_input_handle_text(input, &event->text);
            break;
        }
        case SDL_FINGERDOWN:
        case SDL_FINGERUP:
        case SDL_FINGERMOTION: {
            stream_input_handle_touch(input, &event->tfinger);
            break;
        }
        default:
            return false;
    }
    return true;
}

void session_cancel_screen_touch(session_t *session) {
    session_stop_sweep(session,true);
    if (session && session->input.started) stream_input_cancel_touch(&session->input);
}

void session_update_touchpad_tap_hold(session_t *session) {
    update_sweep(session);
    if (!session_accepting_input(session)) {
        return;
    }

    stream_input_t *input = &session->input;
    if (input->gesture.menu || input->gesture.keyboard) {
        bool keyboard=input->gesture.keyboard;
        stream_input_cancel_touch(input);
        streaming_touch_action(keyboard);
        return;
    }
    if (input->touchpads != NULL) {
        stream_input_update_touchpad_tap_hold(input);
    }
}
