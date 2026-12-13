#ifndef _INDICATOR_DRAW_H
#define _INDICATOR_DRAW_H

#include <stdbool.h>
#include <stddef.h>
#include <time.h>

#include <cairo.h>

#include "unlock_indicator.h"

/* Logical sizes (at 96 DPI) of the overlays. The password box is a long rectangle. */
#define BOX_WIDTH 320
#define BOX_HEIGHT 150
/* Room around the box for its glow. */
#define BOX_PAD 10
#define BUTTON_WIDTH (BOX_WIDTH + 2 * BOX_PAD)
#define BUTTON_HEIGHT (BOX_HEIGHT + 2 * BOX_PAD)
/* Free room on each side of the box for the shake animation. */
#define SHAKE_MARGIN 24
#define BUTTON_AREA_WIDTH (BUTTON_WIDTH + 2 * SHAKE_MARGIN)
#define SHAKE_DURATION 0.55
#define SHAKE_AMPLITUDE 17.0
#define SHAKE_FREQUENCY 7.0
/* Number of dots drawn at most, older characters scroll out of sight. */
#define DOTS_MAX 24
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
    /* Number of typed characters, drawn as dots. */
    size_t chars;
} indicator_t;

/*
 * Draws the unlock indicator, a long rounded rectangle with a field of password
 * dots, into a BUTTON_WIDTH x BUTTON_HEIGHT area.
 */
void draw_indicator(cairo_t *ctx, const indicator_t *indicator);

/*
 * Horizontal offset in logical pixels of the box, `elapsed` seconds after a
 * wrong password. It is a decaying oscillation and exactly 0 before the start
 * and after SHAKE_DURATION.
 */
double shake_offset(double elapsed);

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
 * by the same factor horizontally and vertically, so it gets wider and higher
 * in equal measure and keeps its proportions.
 */
void draw_clock(cairo_t *ctx, const char *time_text, const char *date_text, int stretch);

#endif
