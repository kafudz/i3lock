#include <config.h>

#include <stddef.h>

#include "throttle.h"

bool throttle_allow(throttle_t *throttle, double now, double *retry_in) {
    if (throttle->count == 0 ||
        now < throttle->window_start ||
        now - throttle->window_start >= throttle->window) {
        throttle->window_start = now;
        throttle->count = 0;
    }

    if (throttle->count < throttle->limit) {
        throttle->count++;
        return true;
    }

    if (retry_in != NULL) {
        *retry_in = throttle->window - (now - throttle->window_start);
    }
    return false;
}
