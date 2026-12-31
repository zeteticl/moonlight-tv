#pragma once
#include "app.h"
#include "menu_options.h"

// Main thread only. Trial UI options must never be written to moonlight.ini.
extern lab_options_t *menu_trial;
static inline lab_options_t *menu_current(void) {
    return menu_trial ? menu_trial : &app_configuration->lab;
}
