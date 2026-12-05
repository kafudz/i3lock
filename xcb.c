/*
 * vim:ts=4:sw=4:expandtab
 *
 * © 2010 Michael Stapelberg
 *
 * xcb.c: contains all functions which use XCB to talk to X11. Mostly wrappers
 *        around the rather complicated/ugly parts of the XCB API.
 *
 */
#include <xcb/xcb.h>
#include <xcb/xcb_aux.h>
#include <xcb/xcb_image.h>
#include <stdio.h>
#include <stdlib.h>
#include <stdbool.h>
#include <stdint.h>
#include <string.h>
#include <unistd.h>
#include <err.h>
#include <time.h>

#include "cursors.h"
#include "unlock_indicator.h"
#include "util.h"
#include "xcb.h"

xcb_connection_t *conn;
xcb_screen_t *screen;

static xcb_atom_t _NET_WM_BYPASS_COMPOSITOR = XCB_NONE;
static xcb_atom_t _NET_ACTIVE_WINDOW = XCB_NONE;

#define curs_invisible_width 8
#define curs_invisible_height 8

static unsigned char curs_invisible_bits[] = {
    0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00};

#define curs_windows_width 11
#define curs_windows_height 19

static unsigned char curs_windows_bits[] = {
    0xfe, 0x07, 0xfc, 0x07, 0xfa, 0x07, 0xf6, 0x07, 0xee, 0x07, 0xde, 0x07,
    0xbe, 0x07, 0x7e, 0x07, 0xfe, 0x06, 0xfe, 0x05, 0x3e, 0x00, 0xb6, 0x07,
    0x6a, 0x07, 0x6c, 0x07, 0xde, 0x06, 0xdf, 0x06, 0xbf, 0x05, 0xbf, 0x05,
    0x7f, 0x06};

#define mask_windows_width 11
#define mask_windows_height 19

static unsigned char mask_windows_bits[] = {
    0x01, 0x00, 0x03, 0x00, 0x07, 0x00, 0x0f, 0x00, 0x1f, 0x00, 0x3f, 0x00,
    0x7f, 0x00, 0xff, 0x00, 0xff, 0x01, 0xff, 0x03, 0xff, 0x07, 0x7f, 0x00,
    0xf7, 0x00, 0xf3, 0x00, 0xe1, 0x01, 0xe0, 0x01, 0xc0, 0x03, 0xc0, 0x03,
    0x80, 0x01};

static bool intern_atom(xcb_connection_t *conn, const char *name, xcb_atom_t *atom) {
    xcb_generic_error_t *error = NULL;
    xcb_intern_atom_reply_t *reply = xcb_intern_atom_reply(
        conn,
        xcb_intern_atom(conn, 0, (uint16_t)strlen(name), name),
        &error);

    if (reply == NULL) {
        if (error != NULL) {
            fprintf(stderr, "X11 Error %d while interning %s\n", error->error_code, name);
            free(error);
        }
        return false;
    }

    *atom = reply->atom;
    free(reply);
    return true;
}

static uint32_t get_colorpixel(const char *hex) {
    uint32_t pixel = 0;
    if (!parse_hex_color(hex, &pixel)) {
        fprintf(stderr, "Invalid color: %s\n", hex != NULL ? hex : "(null)");
        return 0;
    }
    return pixel;
}

xcb_visualtype_t *get_root_visual_type(xcb_screen_t *scr) {
    xcb_visualtype_t *visual_type = NULL;
    xcb_depth_iterator_t depth_iter;
    xcb_visualtype_iterator_t visual_iter;

    for (depth_iter = xcb_screen_allowed_depths_iterator(scr);
         depth_iter.rem;
         xcb_depth_next(&depth_iter)) {
        for (visual_iter = xcb_depth_visuals_iterator(depth_iter.data);
             visual_iter.rem;
             xcb_visualtype_next(&visual_iter)) {
            if (scr->root_visual != visual_iter.data->visual_id) {
                continue;
            }

            visual_type = visual_iter.data;
            return visual_type;
        }
    }

    return NULL;
}

xcb_pixmap_t create_bg_pixmap(xcb_connection_t *conn, xcb_screen_t *scr, const uint32_t *resolution, const char *color) {
    if (resolution == NULL || resolution[0] == 0 || resolution[1] == 0 ||
        resolution[0] > UINT16_MAX || resolution[1] > UINT16_MAX) {
        return XCB_NONE;
    }

    xcb_pixmap_t bg_pixmap = xcb_generate_id(conn);
    xcb_create_pixmap(conn, scr->root_depth, bg_pixmap, scr->root,
                      (uint16_t)resolution[0], (uint16_t)resolution[1]);

    /* Generate a Graphics Context and fill the pixmap with background color
     * (for images that are smaller than your screen) */
    xcb_gcontext_t gc = xcb_generate_id(conn);
    uint32_t values[] = {get_colorpixel(color)};
    xcb_create_gc(conn, gc, bg_pixmap, XCB_GC_FOREGROUND, values);
    xcb_rectangle_t rect = {0, 0, (uint16_t)resolution[0], (uint16_t)resolution[1]};
    xcb_poly_fill_rectangle(conn, bg_pixmap, gc, 1, &rect);
    xcb_free_gc(conn, gc);

    return bg_pixmap;
}

xcb_window_t open_fullscreen_window(xcb_connection_t *conn, xcb_screen_t *scr, const char *color, xcb_pixmap_t pixmap) {
    uint32_t mask = 0;
    uint32_t values[3];
    xcb_window_t win = xcb_generate_id(conn);

    if (pixmap == XCB_NONE) {
        mask |= XCB_CW_BACK_PIXEL;
        values[0] = get_colorpixel(color);
    } else {
        mask |= XCB_CW_BACK_PIXMAP;
        values[0] = pixmap;
    }

    mask |= XCB_CW_OVERRIDE_REDIRECT;
    values[1] = 1;

    mask |= XCB_CW_EVENT_MASK;
    values[2] = XCB_EVENT_MASK_EXPOSURE |
                XCB_EVENT_MASK_KEY_PRESS |
                XCB_EVENT_MASK_KEY_RELEASE |
                XCB_EVENT_MASK_VISIBILITY_CHANGE |
                XCB_EVENT_MASK_STRUCTURE_NOTIFY;

    xcb_create_window(conn,
                      XCB_COPY_FROM_PARENT,
                      win,       /* the window id */
                      scr->root, /* parent == root */
                      0, 0,
                      scr->width_in_pixels,
                      scr->height_in_pixels, /* dimensions */
                      0,                     /* border = 0, we draw our own */
                      XCB_WINDOW_CLASS_INPUT_OUTPUT,
                      XCB_WINDOW_CLASS_COPY_FROM_PARENT, /* copy visual from parent */
                      mask,
                      values);

    char *name = "i3lock";
    xcb_change_property(conn,
                        XCB_PROP_MODE_REPLACE,
                        win,
                        XCB_ATOM_WM_NAME,
                        XCB_ATOM_STRING,
                        8,
                        (uint32_t)strlen(name),
                        name);

    xcb_change_property(conn,
                        XCB_PROP_MODE_REPLACE,
                        win,
                        XCB_ATOM_WM_CLASS,
                        XCB_ATOM_STRING,
                        8,
                        2 * (uint32_t)(strlen("i3lock") + 1),
                        "i3lock\0i3lock\0");

    const uint32_t bypass_compositor = 1; /* disable compositing */
    if (_NET_WM_BYPASS_COMPOSITOR == XCB_NONE) {
        (void)intern_atom(conn, "_NET_WM_BYPASS_COMPOSITOR", &_NET_WM_BYPASS_COMPOSITOR);
    }
    if (_NET_WM_BYPASS_COMPOSITOR != XCB_NONE) {
        xcb_change_property(conn,
                            XCB_PROP_MODE_REPLACE,
                            win,
                            _NET_WM_BYPASS_COMPOSITOR,
                            XCB_ATOM_CARDINAL,
                            32,
                            1,
                            &bypass_compositor);
    }

    /* Map the window (= make it visible) */
    xcb_map_window(conn, win);

    /* Raise window (put it on top) */
    values[0] = XCB_STACK_MODE_ABOVE;
    xcb_configure_window(conn, win, XCB_CONFIG_WINDOW_STACK_MODE, values);

    /* Ensure that the window is created and set up before returning */
    xcb_aux_sync(conn);

    return win;
}

static double monotonic_seconds(void) {
    struct timespec ts;
    if (clock_gettime(CLOCK_MONOTONIC, &ts) != 0) {
        return 0.0;
    }
    return (double)ts.tv_sec + (double)ts.tv_nsec / 1e9;
}

static bool try_grab_pointer(xcb_connection_t *conn, xcb_screen_t *scr, xcb_cursor_t cursor) {
    xcb_grab_pointer_cookie_t cookie = xcb_grab_pointer(
        conn,
        false,               /* get all pointer events specified by the following mask */
        scr->root,           /* grab the root window */
        XCB_NONE,            /* which events to let through */
        XCB_GRAB_MODE_ASYNC, /* pointer events should continue as normal */
        XCB_GRAB_MODE_ASYNC, /* keyboard mode */
        XCB_NONE,            /* confine_to = in which window should the cursor stay */
        cursor,              /* we change the cursor to whatever the user wanted */
        XCB_CURRENT_TIME);

    xcb_grab_pointer_reply_t *reply = xcb_grab_pointer_reply(conn, cookie, NULL);
    bool success = reply != NULL && reply->status == XCB_GRAB_STATUS_SUCCESS;
    free(reply);
    return success;
}

static bool try_grab_keyboard(xcb_connection_t *conn, xcb_screen_t *scr) {
    xcb_grab_keyboard_cookie_t cookie = xcb_grab_keyboard(
        conn,
        true,      /* report events */
        scr->root, /* grab the root window */
        XCB_CURRENT_TIME,
        XCB_GRAB_MODE_ASYNC, /* process events as normal, do not require sync */
        XCB_GRAB_MODE_ASYNC);

    xcb_grab_keyboard_reply_t *reply = xcb_grab_keyboard_reply(conn, cookie, NULL);
    bool success = reply != NULL && reply->status == XCB_GRAB_STATUS_SUCCESS;
    free(reply);
    return success;
}

/*
 * Repeatedly tries to grab pointer and keyboard until both succeed or
 * timeout_ms elapsed for one of them. The pause between attempts grows from 1ms
 * to 10ms, so that waiting for another grab to end does not busy-loop.
 *
 * Returns true if both grabs succeeded, false if not.
 *
 */
bool grab_pointer_and_keyboard(xcb_connection_t *conn, xcb_screen_t *scr, xcb_cursor_t cursor, int timeout_ms) {
    if (timeout_ms <= 0) {
        return false;
    }

    const double screen_redraw_timeout = 0.1; /* 100ms */
    bool redrawn = false;
    const double start = monotonic_seconds();

    for (int device = 0; device < 2; device++) {
        const double deadline = monotonic_seconds() + timeout_ms / 1000.0;
        useconds_t pause = 1000;

        while (!(device == 0 ? try_grab_pointer(conn, scr, cursor) : try_grab_keyboard(conn, scr))) {
            if (monotonic_seconds() >= deadline || xcb_connection_has_error(conn)) {
                return false;
            }

            usleep(pause);
            if (pause < 10000) {
                pause += 1000;
            }

            if (!redrawn && (monotonic_seconds() - start) >= screen_redraw_timeout) {
                redraw_screen();
                redrawn = true;
            }
        }
    }

    return true;
}

/*
 * Takes a screenshot of the whole root window. Only the common 32 bits per
 * pixel TrueColor layout is supported, NULL is returned otherwise.
 *
 */
cairo_surface_t *capture_screen(xcb_connection_t *conn, xcb_screen_t *scr) {
    const uint16_t width = scr->width_in_pixels;
    const uint16_t height = scr->height_in_pixels;
    const xcb_setup_t *setup = xcb_get_setup(conn);
    const xcb_visualtype_t *visual = get_root_visual_type(scr);
    const uint32_t one = 1;
    const uint8_t host_order = *(const uint8_t *)&one == 1 ? XCB_IMAGE_ORDER_LSB_FIRST : XCB_IMAGE_ORDER_MSB_FIRST;

    if (width == 0 || height == 0 || visual == NULL || setup->image_byte_order != host_order ||
        visual->red_mask != 0xff0000 || visual->green_mask != 0x00ff00 || visual->blue_mask != 0x0000ff) {
        return NULL;
    }

    xcb_get_image_reply_t *reply = xcb_get_image_reply(
        conn,
        xcb_get_image(conn, XCB_IMAGE_FORMAT_Z_PIXMAP, scr->root, 0, 0, width, height, UINT32_MAX),
        NULL);
    if (reply == NULL) {
        return NULL;
    }

    /* With 32 bits per pixel, rows need no padding. */
    const size_t row_bytes = (size_t)width * 4;
    const int length = xcb_get_image_data_length(reply);
    if (length < 0 || (size_t)length / row_bytes != height || (size_t)length % row_bytes != 0) {
        free(reply);
        return NULL;
    }

    cairo_surface_t *surface = cairo_image_surface_create(CAIRO_FORMAT_RGB24, width, height);
    if (cairo_surface_status(surface) != CAIRO_STATUS_SUCCESS) {
        cairo_surface_destroy(surface);
        surface = NULL;
    } else {
        cairo_surface_flush(surface);
        unsigned char *dest = cairo_image_surface_get_data(surface);
        const size_t stride = (size_t)cairo_image_surface_get_stride(surface);
        const uint8_t *src = xcb_get_image_data(reply);
        for (size_t y = 0; y < height; y++) {
            memcpy(dest + y * stride, src + y * row_bytes, row_bytes);
        }
        cairo_surface_mark_dirty(surface);
    }

    /* The reply holds an unblurred copy of the screen. */
    secure_zero(xcb_get_image_data(reply), (size_t)length);
    free(reply);
    return surface;
}

xcb_cursor_t create_cursor(xcb_connection_t *conn, xcb_screen_t *scr, xcb_window_t win, int choice) {
    xcb_pixmap_t bitmap;
    xcb_pixmap_t mask;
    xcb_cursor_t cursor;

    unsigned char *curs_bits;
    unsigned char *mask_bits;
    int curs_w;
    int curs_h;

    switch (choice) {
        case CURS_NONE:
            curs_bits = curs_invisible_bits;
            mask_bits = curs_invisible_bits;
            curs_w = curs_invisible_width;
            curs_h = curs_invisible_height;
            break;
        case CURS_WIN:
            curs_bits = curs_windows_bits;
            mask_bits = mask_windows_bits;
            curs_w = curs_windows_width;
            curs_h = curs_windows_height;
            break;
        case CURS_DEFAULT:
        default:
            return XCB_NONE; /* XCB_NONE is xcb's way of saying "don't change the cursor" */
    }

    bitmap = xcb_create_pixmap_from_bitmap_data(conn,
                                                win,
                                                curs_bits,
                                                curs_w,
                                                curs_h,
                                                1,
                                                scr->white_pixel,
                                                scr->black_pixel,
                                                NULL);

    mask = xcb_create_pixmap_from_bitmap_data(conn,
                                              win,
                                              mask_bits,
                                              curs_w,
                                              curs_h,
                                              1,
                                              scr->white_pixel,
                                              scr->black_pixel,
                                              NULL);

    cursor = xcb_generate_id(conn);

    xcb_create_cursor(conn,
                      cursor,
                      bitmap,
                      mask,
                      65535, 65535, 65535,
                      0, 0, 0,
                      0, 0);

    xcb_free_pixmap(conn, bitmap);
    xcb_free_pixmap(conn, mask);

    return cursor;
}

static void _init_net_active_window(xcb_connection_t *conn) {
    if (_NET_ACTIVE_WINDOW != XCB_NONE) {
        /* already initialized */
        return;
    }
    (void)intern_atom(conn, "_NET_ACTIVE_WINDOW", &_NET_ACTIVE_WINDOW);
}

xcb_window_t find_focused_window(xcb_connection_t *conn, const xcb_window_t root) {
    xcb_window_t result = XCB_NONE;

    _init_net_active_window(conn);
    if (_NET_ACTIVE_WINDOW == XCB_NONE) {
        return XCB_NONE;
    }

    xcb_get_property_reply_t *prop_reply = xcb_get_property_reply(
        conn,
        xcb_get_property_unchecked(
            conn, false, root, _NET_ACTIVE_WINDOW, XCB_GET_PROPERTY_TYPE_ANY, 0, 1 /* word */),
        NULL);
    if (prop_reply == NULL) {
        goto out;
    }
    if (xcb_get_property_value_length(prop_reply) < (int)sizeof(xcb_window_t)) {
        goto out_prop;
    }
    if (prop_reply->type != XCB_ATOM_WINDOW) {
        goto out_prop;
    }

    result = *((xcb_window_t *)xcb_get_property_value(prop_reply));

out_prop:
    free(prop_reply);
out:
    return result;
}

void set_focused_window(xcb_connection_t *conn, const xcb_window_t root, const xcb_window_t window) {
    _init_net_active_window(conn);
    if (_NET_ACTIVE_WINDOW == XCB_NONE) {
        return;
    }

    xcb_client_message_event_t ev;
    memset(&ev, '\0', sizeof(xcb_client_message_event_t));

    ev.response_type = XCB_CLIENT_MESSAGE;
    ev.window = window;
    ev.type = _NET_ACTIVE_WINDOW;
    ev.format = 32;
    ev.data.data32[0] = 2; /* 2 = pager */

    xcb_send_event(conn, false, root, XCB_EVENT_MASK_SUBSTRUCTURE_REDIRECT, (char *)&ev);
    xcb_flush(conn);
}
