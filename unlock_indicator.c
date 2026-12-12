/*
 * vim:ts=4:sw=4:expandtab
 *
 * © 2010 Michael Stapelberg
 *
 * See LICENSE for licensing information
 *
 */
#include <stdbool.h>
#include <stdlib.h>
#include <stdio.h>
#include <string.h>
#include <math.h>
#include <time.h>
#include <xcb/xcb.h>
#include <xkbcommon/xkbcommon.h>
#include <cairo.h>
#include <cairo/cairo-xcb.h>

#include "i3lock.h"
#include "xcb.h"
#include "unlock_indicator.h"
#include "randr.h"
#include "dpi.h"
#include "password.h"
#include "util.h"
#include "indicator_draw.h"
#include "password.h"
#include "blur.h"

/*******************************************************************************
 * Variables defined in i3lock.c.
 ******************************************************************************/

extern bool debug_mode;

/* The lock window. */
extern xcb_window_t win;

/* The current resolution of the X11 root window. */
extern uint32_t last_resolution[2];

/* Whether the unlock indicator is enabled (defaults to true). */
extern bool unlock_indicator;

/* List of pressed modifiers, or NULL if none are pressed. */
extern char *modifier_string;
/* Name of the current keyboard layout or NULL if not initialized. */
char *layout_string = NULL;

/* A Cairo surface containing the specified image (-i), if any. */
extern cairo_surface_t *img;

/* Whether the image should be tiled. */
extern bool tile;
/* The background color to use (in hex). */
extern char color[7];

/* Whether the failed attempts should be displayed. */
extern bool show_failed_attempts;
/* Whether keyboard layout should be displayed. */
extern bool show_keyboard_layout;
/* Number of failed unlock attempts. */
extern int failed_attempts;
/* Whether the clock is displayed. */
extern bool show_clock;
/* Horizontal stretch of the clock in percent. */
extern int clock_stretch;
/* Blurred background, takes precedence over img. */
extern cairo_surface_t *blurred;

extern struct xkb_keymap *xkb_keymap;
extern struct xkb_state *xkb_state;

/*******************************************************************************
 * Variables defined in xcb.c.
 ******************************************************************************/

/* The root screen, to determine the DPI. */
extern xcb_screen_t *screen;

/*******************************************************************************
 * Local variables.
 ******************************************************************************/

/* Cache the screen’s visual, necessary for creating a Cairo context. */
static xcb_visualtype_t *vistype;

/* Maintain the current unlock/PAM state to draw the appropriate unlock
 * indicator. */
unlock_state_t unlock_state;
auth_state_t auth_state;

/* The background pixmap without any indicator, and the pixmap which is
 * currently displayed (background plus indicator). Keeping both avoids
 * re-rendering the background image on every keypress. */
static xcb_pixmap_t base_pixmap = XCB_NONE;
static xcb_pixmap_t bg_pixmap = XCB_NONE;
static xcb_gcontext_t bg_gc = XCB_NONE;
static uint32_t bg_resolution[2];

/* Set when the whole window must be repainted, not only the overlays. */
static bool full_repaint = true;

static void string_append(char **string_ptr, const char *appended) {
    char *tmp = NULL;
    if (*string_ptr == NULL) {
        if (asprintf(&tmp, "%s", appended) != -1) {
            *string_ptr = tmp;
        }
    } else if (asprintf(&tmp, "%s, %s", *string_ptr, appended) != -1) {
        free(*string_ptr);
        *string_ptr = tmp;
    }
}

static void update_layout_string(void) {
    if (layout_string) {
        free(layout_string);
        layout_string = NULL;
    }

    if (xkb_keymap == NULL || xkb_state == NULL) {
        return;
    }

    xkb_layout_index_t num_layouts = xkb_keymap_num_layouts(xkb_keymap);
    for (xkb_layout_index_t i = 0; i < num_layouts; ++i) {
        if (xkb_state_layout_index_is_active(xkb_state, i, XKB_STATE_LAYOUT_EFFECTIVE)) {
            const char *name = xkb_keymap_layout_get_name(xkb_keymap, i);
            if (name) {
                string_append(&layout_string, name);
            }
        }
    }
}

/* check_modifier_keys describes the currently active modifiers (Caps Lock, Alt,
   Num Lock or Super) in the modifier_string variable. */
static void check_modifier_keys(void) {
    if (xkb_keymap == NULL || xkb_state == NULL) {
        return;
    }

    xkb_mod_index_t idx, num_mods;
    const char *mod_name;

    num_mods = xkb_keymap_num_mods(xkb_keymap);

    for (idx = 0; idx < num_mods; idx++) {
        if (!xkb_state_mod_index_is_active(xkb_state, idx, XKB_STATE_MODS_EFFECTIVE)) {
            continue;
        }

        mod_name = xkb_keymap_mod_get_name(xkb_keymap, idx);
        if (mod_name == NULL) {
            continue;
        }

        /* Replace certain xkb names with nicer, human-readable ones. */
        if (strcmp(mod_name, XKB_MOD_NAME_CAPS) == 0) {
            mod_name = "Caps Lock";
        } else if (strcmp(mod_name, XKB_MOD_NAME_NUM) == 0) {
            mod_name = "Num Lock";
        } else {
            /* Show only Caps Lock and Num Lock, other modifiers (e.g. Shift)
             * leak state about the password. */
            continue;
        }
        string_append(&modifier_string, mod_name);
    }
}

static bool ensure_visual(void) {
    if (vistype == NULL) {
        vistype = get_root_visual_type(screen);
    }
    return vistype != NULL;
}

static void get_background_rgb(double *red, double *green, double *blue) {
    uint32_t pixel = 0;
    if (!parse_hex_color(color, &pixel)) {
        pixel = 0;
    }

    *red = ((pixel >> 16) & 0xff) / 255.0;
    *green = ((pixel >> 8) & 0xff) / 255.0;
    *blue = (pixel & 0xff) / 255.0;
}

/*
 * Renders the static background (color and optional image) into the given
 * pixmap. This is only done when the pixmap is (re)created, not on every
 * redraw.
 */
static void render_background(xcb_pixmap_t pixmap) {
    cairo_surface_t *xcb_output = cairo_xcb_surface_create(conn, pixmap, vistype, (int)last_resolution[0], (int)last_resolution[1]);
    if (cairo_surface_status(xcb_output) != CAIRO_STATUS_SUCCESS) {
        fprintf(stderr, "Could not create background surface: %s\n",
                cairo_status_to_string(cairo_surface_status(xcb_output)));
        cairo_surface_destroy(xcb_output);
        return;
    }

    cairo_t *ctx = cairo_create(xcb_output);

    /* Explicitly clear the entire pixmap with the background color to get a
     * defined state. */
    double red, green, blue;
    get_background_rgb(&red, &green, &blue);
    cairo_set_source_rgb(ctx, red, green, blue);
    cairo_rectangle(ctx, 0, 0, last_resolution[0], last_resolution[1]);
    cairo_fill(ctx);

    if (blurred) {
        /* Scale the small blurred copy back up and dim it slightly. */
        cairo_save(ctx);
        cairo_scale(ctx,
                    (double)last_resolution[0] / cairo_image_surface_get_width(blurred),
                    (double)last_resolution[1] / cairo_image_surface_get_height(blurred));
        cairo_set_source_surface(ctx, blurred, 0, 0);
        cairo_pattern_set_filter(cairo_get_source(ctx), CAIRO_FILTER_BILINEAR);
        cairo_pattern_set_extend(cairo_get_source(ctx), CAIRO_EXTEND_PAD);
        cairo_paint(ctx);
        cairo_restore(ctx);
        cairo_set_source_rgba(ctx, 0.03, 0.04, 0.07, BLUR_DIM);
        cairo_paint(ctx);
    } else if (img) {
        if (!tile) {
            cairo_set_source_surface(ctx, img, 0, 0);
            cairo_paint(ctx);
        } else {
            /* create a pattern and fill a rectangle as big as the screen */
            cairo_pattern_t *pattern = cairo_pattern_create_for_surface(img);
            cairo_set_source(ctx, pattern);
            cairo_pattern_set_extend(pattern, CAIRO_EXTEND_REPEAT);
            cairo_rectangle(ctx, 0, 0, last_resolution[0], last_resolution[1]);
            cairo_fill(ctx);
            cairo_pattern_destroy(pattern);
        }
    }

    cairo_destroy(ctx);
    cairo_surface_flush(xcb_output);
    cairo_surface_destroy(xcb_output);
}

static double monotonic_seconds_now(void) {
    struct timespec ts;
    if (clock_gettime(CLOCK_MONOTONIC, &ts) != 0) {
        return 0.0;
    }
    return (double)ts.tv_sec + (double)ts.tv_nsec / 1e9;
}

/* Start of the running shake animation, negative if there is none. */
static double shake_started = -1.0;
static size_t shake_chars = 0;

void indicator_shake(size_t chars) {
    shake_started = monotonic_seconds_now();
    shake_chars = chars;
}

bool indicator_shaking(void) {
    return shake_started >= 0 && monotonic_seconds_now() - shake_started < SHAKE_DURATION;
}

static bool indicator_visible(void) {
    return unlock_indicator &&
           !(unlock_state < STATE_KEY_PRESSED && auth_state <= STATE_AUTH_IDLE);
}

static void draw_ring_overlay(cairo_t *ctx) {
    const bool shaking = indicator_shaking();
    size_t chars = password_chars();
    if (chars == 0 && shaking) {
        /* the typed password is already gone, show what was wrong */
        chars = shake_chars;
    }

    const indicator_t indicator = {
        .unlock_state = unlock_state,
        .auth_state = auth_state,
        .modifiers = modifier_string,
        .layout = show_keyboard_layout ? layout_string : NULL,
        .failed_attempts = show_failed_attempts ? failed_attempts : 0,
        .chars = chars,
    };

    const double elapsed = shaking ? monotonic_seconds_now() - shake_started : 0.0;
    cairo_translate(ctx, SHAKE_MARGIN + shake_offset(elapsed), 0);
    draw_indicator(ctx, &indicator);
}

static void draw_clock_overlay(cairo_t *ctx) {
    char time_text[16] = "";
    char date_text[64] = "";
    const time_t now = time(NULL);
    struct tm tm;

    if (localtime_r(&now, &tm) == NULL ||
        strftime(time_text, sizeof(time_text), "%H:%M", &tm) == 0 ||
        !format_date(&tm, date_text, sizeof(date_text))) {
        return;
    }
    draw_clock(ctx, time_text, date_text, clock_stretch);
}

/*
 * Renders an overlay of the given logical size into a new image surface, scaled
 * according to the DPI setting. Returns NULL on error.
 */
static cairo_surface_t *render_overlay(int width, int height, void (*draw)(cairo_t *)) {
    const double scaling_factor = get_dpi_value() / 96.0;
    cairo_surface_t *surface = cairo_image_surface_create(CAIRO_FORMAT_ARGB32,
                                                          (int)ceil(scaling_factor * width),
                                                          (int)ceil(scaling_factor * height));
    if (cairo_surface_status(surface) != CAIRO_STATUS_SUCCESS) {
        fprintf(stderr, "Could not create overlay surface: %s\n",
                cairo_status_to_string(cairo_surface_status(surface)));
        cairo_surface_destroy(surface);
        return NULL;
    }

    cairo_t *ctx = cairo_create(surface);
    cairo_scale(ctx, scaling_factor, scaling_factor);
    draw(ctx);
    cairo_destroy(ctx);
    return surface;
}

/*
 * Restores the background behind one overlay position, composites the overlay
 * (which may be NULL to only erase) and marks that area of the window for
 * repainting. Nothing outside this rectangle is touched, which keeps the CPU
 * and bandwidth cost of a keypress small.
 */
static void update_area(cairo_t *ctx, cairo_surface_t *target, cairo_surface_t *overlay,
                        int x, int y, int width, int height) {
    /* Clip to the screen, X11 coordinates are only 16 bits wide. */
    const int left = x > 0 ? x : 0;
    const int top = y > 0 ? y : 0;
    const int right = x + width < (int)last_resolution[0] ? x + width : (int)last_resolution[0];
    const int bottom = y + height < (int)last_resolution[1] ? y + height : (int)last_resolution[1];
    if (right <= left || bottom <= top) {
        return;
    }

    cairo_surface_flush(target);
    xcb_copy_area(conn, base_pixmap, bg_pixmap, bg_gc,
                  (int16_t)left, (int16_t)top, (int16_t)left, (int16_t)top,
                  (uint16_t)(right - left), (uint16_t)(bottom - top));
    cairo_surface_mark_dirty_rectangle(target, left, top, right - left, bottom - top);

    if (overlay != NULL) {
        cairo_set_source_surface(ctx, overlay, x, y);
        cairo_rectangle(ctx, x, y, width, height);
        cairo_fill(ctx);
        cairo_surface_flush(target);
    }
}

static void clear_window_area(int x, int y, int width, int height) {
    const int left = x > 0 ? x : 0;
    const int top = y > 0 ? y : 0;
    const int right = x + width < (int)last_resolution[0] ? x + width : (int)last_resolution[0];
    const int bottom = y + height < (int)last_resolution[1] ? y + height : (int)last_resolution[1];
    if (right > left && bottom > top) {
        xcb_clear_area(conn, 0, win, (int16_t)left, (int16_t)top,
                       (uint16_t)(right - left), (uint16_t)(bottom - top));
    }
}

/* Pixel position and size of both overlays on one monitor. */
typedef struct {
    int ring_x, ring_y, ring_width, ring_height;
    int clock_x, clock_y, clock_width, clock_height;
} layout_t;

static layout_t monitor_layout(int x, int y, int width, int height) {
    const double scaling_factor = get_dpi_value() / 96.0;
    layout_t layout;

    layout.ring_width = (int)ceil(scaling_factor * BUTTON_AREA_WIDTH);
    layout.ring_height = (int)ceil(scaling_factor * BUTTON_DIAMETER);
    layout.ring_x = x + width / 2 - layout.ring_width / 2;
    layout.ring_y = y + height / 2 - layout.ring_height / 2;
    layout.clock_width = (int)ceil(scaling_factor * clock_area_width(clock_stretch));
    layout.clock_height = (int)ceil(scaling_factor * clock_area_height(clock_stretch));
    layout.clock_x = x + width / 2 - layout.clock_width / 2;
    layout.clock_y = layout.ring_y - layout.clock_height - (int)(scaling_factor * 12);
    if (layout.clock_y < y) {
        layout.clock_y = y;
    }
    return layout;
}

/* Number of positions at which the overlays are drawn. */
static int monitor_count(void) {
    /* Without information about the screens, we place the overlays in the
     * middle of the X root window and hope for the best. */
    return xr_screens > 0 ? xr_screens : 1;
}

static layout_t layout_for(int monitor) {
    if (xr_screens > 0) {
        return monitor_layout(xr_resolutions[monitor].x, xr_resolutions[monitor].y,
                              xr_resolutions[monitor].width, xr_resolutions[monitor].height);
    }
    return monitor_layout(0, 0, (int)last_resolution[0], (int)last_resolution[1]);
}

/*
 * Updates the overlays on every monitor.
 */
static void draw_overlays(void) {
    cairo_surface_t *target = cairo_xcb_surface_create(conn, bg_pixmap, vistype,
                                                       (int)last_resolution[0], (int)last_resolution[1]);
    if (cairo_surface_status(target) != CAIRO_STATUS_SUCCESS) {
        fprintf(stderr, "Could not create output surface: %s\n",
                cairo_status_to_string(cairo_surface_status(target)));
        cairo_surface_destroy(target);
        return;
    }
    cairo_t *ctx = cairo_create(target);

    cairo_surface_t *ring = indicator_visible()
                                ? render_overlay(BUTTON_AREA_WIDTH, BUTTON_DIAMETER, draw_ring_overlay)
                                : NULL;
    cairo_surface_t *clock = show_clock
                                 ? render_overlay(clock_area_width(clock_stretch), clock_area_height(clock_stretch), draw_clock_overlay)
                                 : NULL;

    /* Restore and draw the clock first: on very small screens the areas
     * overlap and the unlock indicator must stay on top. */
    for (int monitor = 0; monitor < monitor_count(); monitor++) {
        const layout_t l = layout_for(monitor);
        if (show_clock) {
            update_area(ctx, target, clock, l.clock_x, l.clock_y, l.clock_width, l.clock_height);
        }
        if (unlock_indicator) {
            update_area(ctx, target, ring, l.ring_x, l.ring_y, l.ring_width, l.ring_height);
        }
    }

    cairo_destroy(ctx);
    cairo_surface_flush(target);
    cairo_surface_destroy(target);
    if (ring != NULL) {
        cairo_surface_destroy(ring);
    }
    if (clock != NULL) {
        cairo_surface_destroy(clock);
    }
}

/*
 * Makes sure the background pixmaps exist and match the current resolution.
 */
static bool ensure_pixmaps(void) {
    if (base_pixmap != XCB_NONE && bg_pixmap != XCB_NONE &&
        bg_resolution[0] == last_resolution[0] &&
        bg_resolution[1] == last_resolution[1]) {
        return true;
    }

    free_bg_pixmap();

    if (!ensure_visual()) {
        fprintf(stderr, "Could not find the root visual\n");
        return false;
    }

    base_pixmap = create_bg_pixmap(conn, screen, last_resolution, color);
    bg_pixmap = create_bg_pixmap(conn, screen, last_resolution, color);
    if (base_pixmap == XCB_NONE || bg_pixmap == XCB_NONE) {
        fprintf(stderr, "Could not allocate background pixmaps\n");
        free_bg_pixmap();
        return false;
    }

    bg_resolution[0] = last_resolution[0];
    bg_resolution[1] = last_resolution[1];

    bg_gc = xcb_generate_id(conn);
    xcb_create_gc(conn, bg_gc, base_pixmap, 0, NULL);

    render_background(base_pixmap);
    xcb_copy_area(conn, base_pixmap, bg_pixmap, bg_gc, 0, 0, 0, 0,
                  (uint16_t)last_resolution[0], (uint16_t)last_resolution[1]);
    full_repaint = true;
    return true;
}

/*
 * Releases the current background pixmaps so that the next redraw_screen() call
 * will allocate new ones with the updated resolution.
 *
 */
void free_bg_pixmap(void) {
    /* Detach the pixmap from the window before freeing it, otherwise the
     * window would briefly reference a destroyed X resource. */
    if (bg_pixmap != XCB_NONE && win != XCB_NONE) {
        xcb_change_window_attributes(conn, win, XCB_CW_BACK_PIXMAP, (uint32_t[]){XCB_NONE});
    }

    if (bg_gc != XCB_NONE) {
        xcb_free_gc(conn, bg_gc);
        bg_gc = XCB_NONE;
    }
    if (base_pixmap != XCB_NONE) {
        xcb_free_pixmap(conn, base_pixmap);
        base_pixmap = XCB_NONE;
    }
    if (bg_pixmap != XCB_NONE) {
        xcb_free_pixmap(conn, bg_pixmap);
        bg_pixmap = XCB_NONE;
    }
    bg_resolution[0] = 0;
    bg_resolution[1] = 0;
}

static bool strings_differ(const char *a, const char *b) {
    if (a == NULL || b == NULL) {
        return a != b;
    }
    return strcmp(a, b) != 0;
}

static void update_keyboard_strings(void) {
    free(modifier_string);
    modifier_string = NULL;
    check_modifier_keys();
    update_layout_string();
}

/*
 * Redraws only if the Caps Lock/Num Lock/layout texts changed while the unlock
 * indicator is visible. XKB sends a state event for every modifier press, most
 * of which change nothing on screen.
 */
void refresh_keyboard_status(void) {
    char *old_modifiers = modifier_string ? strdup(modifier_string) : NULL;
    char *old_layout = layout_string ? strdup(layout_string) : NULL;

    update_keyboard_strings();

    const bool changed = strings_differ(old_modifiers, modifier_string) ||
                         (show_keyboard_layout && strings_differ(old_layout, layout_string));
    free(old_modifiers);
    free(old_layout);

    if (changed && indicator_visible()) {
        redraw_screen();
    }
}

/*
 * Draws the current state on top of the static background and repaints the
 * affected parts of the window.
 *
 */
void redraw_screen(void) {
    DEBUG("redraw_screen(unlock_state = %d, auth_state = %d)\n", unlock_state, auth_state);

    update_keyboard_strings();

    if (!ensure_pixmaps()) {
        return;
    }

    draw_overlays();

    xcb_change_window_attributes(conn, win, XCB_CW_BACK_PIXMAP, (uint32_t[]){bg_pixmap});
    if (full_repaint) {
        xcb_clear_area(conn, 0, win, 0, 0, (uint16_t)last_resolution[0], (uint16_t)last_resolution[1]);
        full_repaint = false;
    } else {
        for (int monitor = 0; monitor < monitor_count(); monitor++) {
            const layout_t l = layout_for(monitor);
            if (show_clock) {
                clear_window_area(l.clock_x, l.clock_y, l.clock_width, l.clock_height);
            }
            if (unlock_indicator) {
                clear_window_area(l.ring_x, l.ring_y, l.ring_width, l.ring_height);
            }
        }
    }
    xcb_flush(conn);
}

/*
 * Hides the unlock indicator completely when there is no content in the
 * password buffer.
 *
 */
void clear_indicator(void) {
    if (password_length() == 0) {
        unlock_state = STATE_STARTED;
    } else {
        unlock_state = STATE_KEY_PRESSED;
    }
    redraw_screen();
}
