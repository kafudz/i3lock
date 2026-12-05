#ifndef _INDICATOR_DRAW_H
#define _INDICATOR_DRAW_H

#include <stdbool.h>

#include <cairo.h>

#include "unlock_indicator.h"

/* Logical sizes (at 96 DPI) of the two overlays. */
#define BUTTON_RADIUS 90
#define BUTTON_CENTER (BUTTON_RADIUS + 10)
#define BUTTON_DIAMETER (2 * BUTTON_CENTER)
#define CLOCK_WIDTH 520
#define CLOCK_HEIGHT 150

typedef struct {
    unlock_state_t unlock_state;
    auth_state_t auth_state;
    /* Optional texts, each may be NULL. */
    const char *modifiers;
    const char *layout;
    /* 0 hides the counter of failed attempts. */
    int failed_attempts;
    /* Start angle of the keypress highlight, in radians. */
    double highlight_start;
} indicator_t;

/* Draws the unlock indicator into a BUTTON_DIAMETER sized square. */
void draw_ring(cairo_t *ctx, const indicator_t *indicator);

/* Draws time and date into a CLOCK_WIDTH x CLOCK_HEIGHT area. */
void draw_clock(cairo_t *ctx, const char *time_text, const char *date_text);

#endif
