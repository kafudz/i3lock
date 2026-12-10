#ifndef _INDICATOR_DRAW_H
#define _INDICATOR_DRAW_H

#include <stdbool.h>
#include <stddef.h>
#include <time.h>

#include <cairo.h>

#include "unlock_indicator.h"

/* Logical sizes (at 96 DPI) of the two overlays. */
#define BUTTON_RADIUS 90
#define BUTTON_CENTER (BUTTON_RADIUS + 10)
#define BUTTON_DIAMETER (2 * BUTTON_CENTER)
#define CLOCK_WIDTH 520
/* Horizontal stretch of the time in percent. */
#define CLOCK_STRETCH_DEFAULT 140
#define CLOCK_STRETCH_MIN 100
#define CLOCK_STRETCH_MAX 300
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

/*
 * Writes the date in Indonesian, such as "Sabtu, 5 Desember". The names are
 * built in, so no id_ID locale has to be installed. Returns false if tm is out
 * of range or the buffer is too small.
 */
bool format_date(const struct tm *tm, char *buffer, size_t size);

/* Logical width of the clock area for a stretch given in percent. */
int clock_area_width(int stretch);

/* Logical height of the clock area, the time grows taller as it grows wider. */
int clock_area_height(int stretch);

/*
 * Draws time and date into a clock_area_width(stretch) x clock_area_height(stretch)
 * area. Only the time is scaled, the date keeps its natural size. The time grows
 * by the stretch horizontally and by its square root vertically, so it gets wider
 * and higher in balance and keeps pleasant proportions.
 */
void draw_clock(cairo_t *ctx, const char *time_text, const char *date_text, int stretch);

#endif
