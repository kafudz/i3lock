/*
 * Draws every state of the unlock indicator on a blurred background. Run with a
 * file name argument to write a PNG preview.
 */
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include <cairo.h>

#include "blur.h"
#include "image.h"
#include "indicator_draw.h"

#define SHEET_WIDTH 960
#define SHEET_HEIGHT 940

/* A fake desktop with a few "windows" to blur. */
static cairo_surface_t *fake_desktop(void) {
    const uint32_t size[2] = {SHEET_WIDTH, SHEET_HEIGHT};
    cairo_surface_t *surface = compose_background(NULL, false, "1e2a4a", size);
    if (surface == NULL) {
        return NULL;
    }
    cairo_t *ctx = cairo_create(surface);
    const double windows[][7] = {
        {40, 50, 420, 300, 0.93, 0.93, 0.95},
        {380, 190, 520, 380, 0.16, 0.55, 0.62},
        {90, 400, 300, 200, 0.85, 0.40, 0.35},
        {620, 30, 280, 180, 0.95, 0.72, 0.30},
    };
    for (size_t i = 0; i < sizeof(windows) / sizeof(windows[0]); i++) {
        const double *w = windows[i];
        cairo_set_source_rgb(ctx, w[4], w[5], w[6]);
        cairo_rectangle(ctx, w[0], w[1], w[2], w[3]);
        cairo_fill(ctx);
        cairo_set_source_rgb(ctx, 0.1, 0.1, 0.1);
        for (int line = 0; line < 8; line++) {
            cairo_rectangle(ctx, w[0] + 20, w[1] + 25 + line * 20, w[2] - 60 - (line % 3) * 40, 8);
        }
        cairo_fill(ctx);
    }
    cairo_destroy(ctx);
    return surface;
}

int main(int argc, char *argv[]) {
    cairo_surface_t *desktop = fake_desktop();
    cairo_surface_t *blurred = blur_surface(desktop, BLUR_RADIUS_DEFAULT);
    cairo_surface_t *sheet = cairo_image_surface_create(CAIRO_FORMAT_RGB24, SHEET_WIDTH, SHEET_HEIGHT);
    if (desktop == NULL || blurred == NULL) {
        fprintf(stderr, "FAIL: could not create the background\n");
        return EXIT_FAILURE;
    }

    cairo_t *ctx = cairo_create(sheet);
    cairo_save(ctx);
    cairo_scale(ctx,
                (double)SHEET_WIDTH / cairo_image_surface_get_width(blurred),
                (double)SHEET_HEIGHT / cairo_image_surface_get_height(blurred));
    cairo_set_source_surface(ctx, blurred, 0, 0);
    cairo_pattern_set_extend(cairo_get_source(ctx), CAIRO_EXTEND_PAD);
    cairo_paint(ctx);
    cairo_restore(ctx);
    cairo_set_source_rgba(ctx, 0.03, 0.04, 0.07, BLUR_DIM);
    cairo_paint(ctx);

    cairo_save(ctx);
    cairo_translate(ctx, (SHEET_WIDTH - clock_area_width(CLOCK_STRETCH_DEFAULT)) / 2.0, 24);
    const struct tm date = {.tm_wday = 6, .tm_mday = 5, .tm_mon = 11};
    char date_text[64] = "";
    char tiny[4];
    if (!format_date(&date, date_text, sizeof(date_text)) ||
        strcmp(date_text, "Sabtu, 5 Desember") != 0 ||
        format_date(&date, tiny, sizeof(tiny)) ||
        format_date(&(const struct tm){.tm_wday = 7}, date_text, sizeof(date_text))) {
        fprintf(stderr, "FAIL: format_date\n");
        return EXIT_FAILURE;
    }
    draw_clock(ctx, "11:32", date_text, CLOCK_STRETCH_DEFAULT);
    cairo_restore(ctx);

    const indicator_t states[] = {
        {.unlock_state = STATE_KEY_PRESSED},
        {.unlock_state = STATE_KEY_ACTIVE, .chars = 5, .layout = "English (US)"},
        {.unlock_state = STATE_BACKSPACE_ACTIVE, .chars = 3, .modifiers = "Caps Lock"},
        {.unlock_state = STATE_NOTHING_TO_DELETE},
        {.auth_state = STATE_AUTH_VERIFY, .chars = 9},
        {.auth_state = STATE_AUTH_WRONG, .chars = 9},
        {.unlock_state = STATE_KEY_PRESSED, .failed_attempts = 3, .chars = 26},
        {.auth_state = STATE_I3LOCK_LOCK_FAILED},
    };
    for (size_t i = 0; i < sizeof(states) / sizeof(states[0]); i++) {
        cairo_save(ctx);
        cairo_translate(ctx, 100 + (double)(i % 2) * 400, 210 + (double)(i / 2) * 180);
        /* the wrong password is drawn in the middle of its shake */
        cairo_translate(ctx, i == 5 ? shake_offset(0.08) : 0.0, 0);
        draw_indicator(ctx, &states[i]);
        cairo_restore(ctx);
    }

    if (clock_area_width(CLOCK_STRETCH_MIN) != CLOCK_WIDTH ||
        clock_area_width(CLOCK_STRETCH_MAX + 500) != CLOCK_WIDTH * CLOCK_STRETCH_MAX / 100 ||
        clock_area_width(-5) != CLOCK_WIDTH ||
        clock_area_height(CLOCK_STRETCH_MIN) != CLOCK_HEIGHT ||
        clock_area_height(CLOCK_STRETCH_MAX) <= clock_area_height(CLOCK_STRETCH_DEFAULT) ||
        clock_area_height(CLOCK_STRETCH_DEFAULT) <= CLOCK_HEIGHT) {
        fprintf(stderr, "FAIL: clock_area_width\n");
        return EXIT_FAILURE;
    }

    double widest = 0;
    for (double t = 0; t < SHAKE_DURATION; t += 0.001) {
        const double offset = shake_offset(t);
        widest = fmax(widest, fabs(offset));
    }
    if (shake_offset(-1) != 0 || shake_offset(0) != 0 || shake_offset(SHAKE_DURATION) != 0 ||
        shake_offset(100) != 0 || widest > SHAKE_AMPLITUDE || widest < SHAKE_AMPLITUDE / 2 ||
        SHAKE_AMPLITUDE >= SHAKE_MARGIN) {
        fprintf(stderr, "FAIL: shake_offset\n");
        return EXIT_FAILURE;
    }

    int status = EXIT_SUCCESS;
    if (cairo_status(ctx) != CAIRO_STATUS_SUCCESS) {
        fprintf(stderr, "FAIL: %s\n", cairo_status_to_string(cairo_status(ctx)));
        status = EXIT_FAILURE;
    }
    if (argc > 1 && cairo_surface_write_to_png(sheet, argv[1]) != CAIRO_STATUS_SUCCESS) {
        fprintf(stderr, "FAIL: could not write %s\n", argv[1]);
        status = EXIT_FAILURE;
    }

    cairo_destroy(ctx);
    cairo_surface_destroy(sheet);
    cairo_surface_destroy(blurred);
    cairo_surface_destroy(desktop);
    return status;
}
