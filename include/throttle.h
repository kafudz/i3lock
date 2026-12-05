#ifndef _THROTTLE_H
#define _THROTTLE_H

#include <stdbool.h>

/* Allows at most `limit` actions per window of `window` seconds. */
typedef struct {
    double window;
    int limit;
    double window_start;
    int count;
} throttle_t;

/*
 * Returns true if an action may run at time `now` (monotonic seconds).
 * Otherwise returns false and stores in *retry_in the number of seconds until
 * the next window opens.
 */
bool throttle_allow(throttle_t *throttle, double now, double *retry_in);

#endif
