/*
 * vim:ts=4:sw=4:expandtab
 *
 * © 2010 Michael Stapelberg
 *
 * See LICENSE for licensing information
 *
 * indicator_draw.c: pure cairo drawing of the unlock indicator and the clock.
 * It does not talk to X11, so it can be rendered in tests.
 *
 */
#include <config.h>

#include <math.h>
#include <stdbool.h>
#include <stdio.h>

#include "indicator_draw.h"

#ifndef M_PI
#define M_PI 3.14159265358979323846
#endif

typedef struct {
    double red;
    double green;
    double blue;
} rgb_t;

static const rgb_t color_idle = {0.54, 0.71, 0.98};   /* soft blue */
static const rgb_t color_key = {0.58, 0.89, 0.84};    /* teal */
static const rgb_t color_erase = {0.98, 0.70, 0.53};  /* peach */
static const rgb_t color_verify = {0.80, 0.65, 0.97}; /* lavender */
static const rgb_t color_wrong = {0.95, 0.55, 0.66};  /* rose */
static const rgb_t color_text = {0.93, 0.94, 0.97};

static void set_color(cairo_t *ctx, rgb_t color, double alpha) {
    cairo_set_source_rgba(ctx, color.red, color.green, color.blue, alpha);
}

static void select_font(cairo_t *ctx, cairo_font_weight_t weight, double size) {
    cairo_select_font_face(ctx, "sans-serif", CAIRO_FONT_SLANT_NORMAL, weight);
    cairo_set_font_size(ctx, size);
}

typedef enum { ALIGN_LEFT,
               ALIGN_CENTER,
               ALIGN_RIGHT } align_t;

/*
 * Draws text with its vertical middle at y and its left edge, middle or right
 * edge at x, shrinking it if it is wider than max_width.
 */
static void aligned_text(cairo_t *ctx, const char *text, align_t align, double x, double y,
                         double size, double max_width) {
    cairo_text_extents_t extents;

    cairo_set_font_size(ctx, size);
    cairo_text_extents(ctx, text, &extents);
    if (extents.width > max_width && extents.width > 0) {
        cairo_set_font_size(ctx, size * max_width / extents.width);
        cairo_text_extents(ctx, text, &extents);
    }

    double start = x - extents.x_bearing;
    if (align == ALIGN_CENTER) {
        start -= extents.width / 2;
    } else if (align == ALIGN_RIGHT) {
        start -= extents.width;
    }
    cairo_move_to(ctx, start, y - (extents.height / 2 + extents.y_bearing));
    cairo_show_text(ctx, text);
    cairo_new_path(ctx);
}

static void centered_text(cairo_t *ctx, const char *text, double x, double y,
                          double size, double max_width) {
    aligned_text(ctx, text, ALIGN_CENTER, x, y, size, max_width);
}

/* A small padlock centered at (x, y). */
static void draw_padlock(cairo_t *ctx, double x, double y, rgb_t color) {
    set_color(ctx, color, 1.0);
    cairo_set_line_cap(ctx, CAIRO_LINE_CAP_ROUND);

    /* shackle */
    cairo_set_line_width(ctx, 5.0);
    cairo_arc(ctx, x, y - 9, 12, M_PI, 2 * M_PI);
    cairo_line_to(ctx, x + 12, y);
    cairo_move_to(ctx, x - 12, y - 9);
    cairo_line_to(ctx, x - 12, y);
    cairo_stroke(ctx);

    /* body with rounded corners */
    const double left = x - 20, top = y - 1, width = 40, height = 30, radius = 7;
    cairo_new_sub_path(ctx);
    cairo_arc(ctx, left + width - radius, top + radius, radius, -M_PI / 2, 0);
    cairo_arc(ctx, left + width - radius, top + height - radius, radius, 0, M_PI / 2);
    cairo_arc(ctx, left + radius, top + height - radius, radius, M_PI / 2, M_PI);
    cairo_arc(ctx, left + radius, top + radius, radius, M_PI, 3 * M_PI / 2);
    cairo_close_path(ctx);
    cairo_fill(ctx);

    /* keyhole */
    cairo_set_source_rgba(ctx, 0.08, 0.09, 0.13, 1.0);
    cairo_arc(ctx, x, y + 11, 4, 0, 2 * M_PI);
    cairo_fill(ctx);
    cairo_set_line_width(ctx, 3.0);
    cairo_move_to(ctx, x, y + 12);
    cairo_line_to(ctx, x, y + 20);
    cairo_stroke(ctx);
}

bool format_date(const struct tm *tm, char *buffer, size_t size) {
    static const char *const days[] = {
        "Minggu", "Senin", "Selasa", "Rabu", "Kamis", "Jumat", "Sabtu"};
    static const char *const months[] = {
        "Januari", "Februari", "Maret", "April", "Mei", "Juni",
        "Juli", "Agustus", "September", "Oktober", "November", "Desember"};

    if (tm == NULL || buffer == NULL ||
        tm->tm_wday < 0 || tm->tm_wday > 6 ||
        tm->tm_mon < 0 || tm->tm_mon > 11) {
        return false;
    }

    const int written = snprintf(buffer, size, "%s, %d %s",
                                 days[tm->tm_wday], tm->tm_mday, months[tm->tm_mon]);
    return written > 0 && (size_t)written < size;
}

static void rounded_rectangle(cairo_t *ctx, double x, double y, double width, double height, double radius) {
    cairo_new_sub_path(ctx);
    cairo_arc(ctx, x + width - radius, y + radius, radius, -M_PI / 2, 0);
    cairo_arc(ctx, x + width - radius, y + height - radius, radius, 0, M_PI / 2);
    cairo_arc(ctx, x + radius, y + height - radius, radius, M_PI / 2, M_PI);
    cairo_arc(ctx, x + radius, y + radius, radius, M_PI, 3 * M_PI / 2);
    cairo_close_path(ctx);
}

double shake_offset(double elapsed) {
    if (elapsed <= 0 || elapsed >= SHAKE_DURATION) {
        return 0.0;
    }
    const double remaining = 1.0 - elapsed / SHAKE_DURATION;
    return SHAKE_AMPLITUDE * remaining * remaining * sin(2 * M_PI * SHAKE_FREQUENCY * elapsed);
}

/* The field in the lower part of the box, with one dot per typed character. */
static void draw_field(cairo_t *ctx, const indicator_t *indicator, rgb_t accent) {
    const double left = BOX_PAD + 24;
    const double width = BOX_WIDTH - 48;
    const double top = BOX_PAD + 92;
    const double height = 40;
    const double center = BUTTON_WIDTH / 2.0;
    const double middle = top + height / 2;
    const bool key = indicator->unlock_state == STATE_KEY_ACTIVE;
    const bool erase = indicator->unlock_state == STATE_BACKSPACE_ACTIVE;

    rounded_rectangle(ctx, left, top, width, height, 14);
    cairo_set_source_rgba(ctx, 0, 0, 0, 0.30);
    cairo_fill_preserve(ctx);
    if (key) {
        set_color(ctx, color_key, 1.0);
    } else if (erase) {
        set_color(ctx, color_erase, 1.0);
    } else {
        set_color(ctx, accent, 0.45);
    }
    cairo_set_line_width(ctx, 2.0);
    cairo_stroke(ctx);

    if (indicator->chars == 0) {
        /* a hint of where the dots will appear */
        for (int i = 0; i < 8; i++) {
            cairo_arc(ctx, center + (i - 3.5) * 22, middle, 3.5, 0, 2 * M_PI);
            set_color(ctx, color_text, 0.18);
            cairo_fill(ctx);
        }
        return;
    }

    /* With more characters than fit, the oldest ones scroll out. */
    const size_t visible = indicator->chars < DOTS_MAX ? indicator->chars : DOTS_MAX;
    const double spacing = fmin(22.0, (width - 24) / (double)visible);
    const double radius = fmin(7.0, spacing * 0.32);
    const double first = center - spacing * (double)(visible - 1) / 2;

    for (size_t i = 0; i < visible; i++) {
        const bool newest = i + 1 == visible;
        const double dot_radius = key && newest ? radius * 1.3 : radius;
        cairo_arc(ctx, first + spacing * (double)i, middle, dot_radius, 0, 2 * M_PI);
        set_color(ctx, key && newest ? color_key : color_text, 1.0);
        cairo_fill(ctx);
    }
}

void draw_indicator(cairo_t *ctx, const indicator_t *indicator) {
    const double center = BUTTON_WIDTH / 2.0;
    const double left = BOX_PAD;
    const double top = BOX_PAD;
    rgb_t accent = color_idle;
    const char *text = NULL;
    char attempts[16];

    switch (indicator->auth_state) {
        case STATE_AUTH_VERIFY:
            accent = color_verify;
            text = "Verifying…";
            break;
        case STATE_AUTH_LOCK:
            accent = color_verify;
            text = "Locking…";
            break;
        case STATE_AUTH_WRONG:
            accent = color_wrong;
            text = "Wrong!";
            break;
        case STATE_I3LOCK_LOCK_FAILED:
            accent = color_wrong;
            text = "Lock failed!";
            break;
        case STATE_AUTH_IDLE:
            if (indicator->unlock_state == STATE_NOTHING_TO_DELETE) {
                accent = color_erase;
                text = "No input";
            } else if (indicator->failed_attempts > 0) {
                accent = color_wrong;
                if (indicator->failed_attempts > 999) {
                    text = "> 999";
                } else {
                    snprintf(attempts, sizeof(attempts), "%d", indicator->failed_attempts);
                    text = attempts;
                }
            }
            break;
    }

    cairo_save(ctx);

    /* translucent box, a soft glow, then the border itself */
    rounded_rectangle(ctx, left, top, BOX_WIDTH, BOX_HEIGHT, 30);
    cairo_set_source_rgba(ctx, 0.08, 0.09, 0.13, 0.72);
    cairo_fill_preserve(ctx);
    set_color(ctx, accent, 0.16);
    cairo_set_line_width(ctx, 16.0);
    cairo_stroke_preserve(ctx);
    set_color(ctx, accent, 0.90);
    cairo_set_line_width(ctx, 5.0);
    cairo_stroke(ctx);

    /* status text or padlock in the upper part */
    select_font(ctx, CAIRO_FONT_WEIGHT_NORMAL, 24.0);
    if (text != NULL) {
        set_color(ctx, color_text, 1.0);
        centered_text(ctx, text, center, top + 52, 26.0, BOX_WIDTH - 140);
    } else {
        draw_padlock(ctx, center, top + 48, accent);
    }

    draw_field(ctx, indicator, accent);

    select_font(ctx, CAIRO_FONT_WEIGHT_NORMAL, 13.0);
    /* keyboard layout in the upper left, pressed locks in the upper right */
    if (indicator->layout != NULL) {
        set_color(ctx, color_text, 0.85);
        aligned_text(ctx, indicator->layout, ALIGN_LEFT, left + 26, top + 26, 13.0, 110);
    }
    if (indicator->modifiers != NULL) {
        set_color(ctx, color_erase, 1.0);
        aligned_text(ctx, indicator->modifiers, ALIGN_RIGHT, left + BOX_WIDTH - 26, top + 26, 13.0, 110);
    }

    cairo_restore(ctx);
}

int clock_area_width(int stretch) {
    if (stretch < CLOCK_STRETCH_MIN) {
        stretch = CLOCK_STRETCH_MIN;
    } else if (stretch > CLOCK_STRETCH_MAX) {
        stretch = CLOCK_STRETCH_MAX;
    }
    return CLOCK_WIDTH * stretch / 100;
}

/* Vertical scale of the time: the same as the horizontal one, so that the
 * digits keep their proportions. */
static double vertical_scale(int stretch) {
    return (double)clock_area_width(stretch) / CLOCK_WIDTH;
}

int clock_area_height(int stretch) {
    /* The glyphs reach about 84 units below the top of the area. */
    return CLOCK_HEIGHT + (int)ceil(84.0 * (vertical_scale(stretch) - 1.0));
}

/* Text with a subtle shadow, readable on bright and dark backgrounds. */
static void shadowed_text(cairo_t *ctx, const char *text, double x, double y, double size,
                          double alpha, double max_width) {
    cairo_set_source_rgba(ctx, 0, 0, 0, 0.45);
    centered_text(ctx, text, x + 1.5, y + 2, size, max_width);
    set_color(ctx, color_text, alpha);
    centered_text(ctx, text, x, y, size, max_width);
}

void draw_clock(cairo_t *ctx, const char *time_text, const char *date_text, int stretch) {
    const double width = clock_area_width(stretch);
    const double factor = width / CLOCK_WIDTH;
    const double lift = vertical_scale(stretch);

    cairo_save(ctx);

    /* Stretch only the time, around the middle of the area. */
    cairo_save(ctx);
    cairo_translate(ctx, width / 2.0, 0);
    cairo_scale(ctx, factor, lift);
    select_font(ctx, CAIRO_FONT_WEIGHT_BOLD, 76.0);
    shadowed_text(ctx, time_text, 0, 56, 76.0, 1.0, (width - 20) / factor);
    cairo_restore(ctx);

    select_font(ctx, CAIRO_FONT_WEIGHT_NORMAL, 20.0);
    shadowed_text(ctx, date_text, width / 2.0, 122 + 84.0 * (lift - 1.0), 20.0, 0.88, width - 20);
    cairo_restore(ctx);
}
