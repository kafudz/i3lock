/*
 * vim:ts=4:sw=4:expandtab
 *
 * See LICENSE for licensing information
 *
 * blur.c: a small, dependency-free blur for the lock screen background. It
 * runs once at startup, never while the screen is idle.
 *
 */
#include <config.h>

#include <stdio.h>
#include <stdlib.h>

#include "blur.h"
#include "util.h"

#define BLUR_PASSES 3
#define BLUR_DOWNSCALE 4

static size_t clamp_index(size_t position, size_t offset, size_t length) {
    /* position + offset, limited to the last valid index */
    return offset < length - position ? position + offset : length - 1;
}

/*
 * One sliding-window box blur over `length` pixels which are `step` pixels
 * apart. `line` is scratch space for at least `length` pixels.
 */
static void blur_line(uint32_t *pixels, size_t length, size_t step, size_t radius, uint32_t *line) {
    for (size_t i = 0; i < length; i++) {
        line[i] = pixels[i * step];
    }

    const uint64_t window = 2 * (uint64_t)radius + 1;
    uint64_t red = 0, green = 0, blue = 0;

    /* Initial window centered on index 0; pixels outside repeat the edge. */
    for (size_t k = 0; k < window; k++) {
        const size_t index = k <= radius ? 0 : clamp_index(0, k - radius, length);
        red += (line[index] >> 16) & 0xff;
        green += (line[index] >> 8) & 0xff;
        blue += line[index] & 0xff;
    }

    for (size_t i = 0; i < length; i++) {
        pixels[i * step] = (uint32_t)(red / window) << 16 |
                           (uint32_t)(green / window) << 8 |
                           (uint32_t)(blue / window);

        const uint32_t leaving = line[i > radius ? i - radius : 0];
        const uint32_t entering = line[clamp_index(i, radius + 1, length)];
        red += (entering >> 16) & 0xff;
        red -= (leaving >> 16) & 0xff;
        green += (entering >> 8) & 0xff;
        green -= (leaving >> 8) & 0xff;
        blue += entering & 0xff;
        blue -= leaving & 0xff;
    }
}

bool blur_pixels(uint32_t *pixels, size_t width, size_t height, size_t stride, size_t radius) {
    if (pixels == NULL || width == 0 || height == 0 || stride < width ||
        radius > BLUR_RADIUS_MAX) {
        return false;
    }
    if (radius == 0) {
        return true;
    }

    const size_t longest = width > height ? width : height;
    uint32_t *line = calloc(longest, sizeof(uint32_t));
    if (line == NULL) {
        return false;
    }

    for (int pass = 0; pass < BLUR_PASSES; pass++) {
        for (size_t y = 0; y < height; y++) {
            blur_line(pixels + y * stride, width, 1, radius, line);
        }
        for (size_t x = 0; x < width; x++) {
            blur_line(pixels + x, height, stride, radius, line);
        }
    }

    /* The scratch line holds screen contents. */
    secure_zero(line, longest * sizeof(uint32_t));
    free(line);
    return true;
}

/* Averages factor x factor blocks of src into dest. */
static void downscale(const unsigned char *src, size_t src_width, size_t src_height, size_t src_stride,
                      unsigned char *dest, size_t dest_width, size_t dest_height, size_t dest_stride,
                      size_t factor) {
    for (size_t y = 0; y < dest_height; y++) {
        uint32_t *out = (uint32_t *)(void *)(dest + y * dest_stride);
        for (size_t x = 0; x < dest_width; x++) {
            uint32_t red = 0, green = 0, blue = 0, count = 0;
            for (size_t sy = y * factor; sy < (y + 1) * factor && sy < src_height; sy++) {
                const uint32_t *in = (const uint32_t *)(const void *)(src + sy * src_stride);
                for (size_t sx = x * factor; sx < (x + 1) * factor && sx < src_width; sx++) {
                    red += (in[sx] >> 16) & 0xff;
                    green += (in[sx] >> 8) & 0xff;
                    blue += in[sx] & 0xff;
                    count++;
                }
            }
            if (count == 0) {
                count = 1;
            }
            out[x] = (red / count) << 16 | (green / count) << 8 | (blue / count);
        }
    }
}

cairo_surface_t *blur_surface(cairo_surface_t *source, int radius) {
    if (source == NULL || radius < 1 || radius > BLUR_RADIUS_MAX ||
        cairo_surface_status(source) != CAIRO_STATUS_SUCCESS ||
        cairo_surface_get_type(source) != CAIRO_SURFACE_TYPE_IMAGE) {
        return NULL;
    }
    const cairo_format_t format = cairo_image_surface_get_format(source);
    if (format != CAIRO_FORMAT_RGB24 && format != CAIRO_FORMAT_ARGB32) {
        return NULL;
    }

    cairo_surface_flush(source);
    const int width = cairo_image_surface_get_width(source);
    const int height = cairo_image_surface_get_height(source);
    const int stride = cairo_image_surface_get_stride(source);
    const unsigned char *data = cairo_image_surface_get_data(source);
    if (data == NULL || width <= 0 || height <= 0 || stride <= 0) {
        return NULL;
    }

    /* Blurring a smaller copy is much faster and looks the same. Small radii
     * use a smaller factor, so that the result is not stronger than asked. */
    const int factor = radius < BLUR_DOWNSCALE ? radius : BLUR_DOWNSCALE;
    const int small_width = (width - 1) / factor + 1;
    const int small_height = (height - 1) / factor + 1;

    cairo_surface_t *result = cairo_image_surface_create(CAIRO_FORMAT_RGB24, small_width, small_height);
    if (cairo_surface_status(result) != CAIRO_STATUS_SUCCESS) {
        cairo_surface_destroy(result);
        return NULL;
    }
    cairo_surface_flush(result);

    unsigned char *small = cairo_image_surface_get_data(result);
    const int small_stride = cairo_image_surface_get_stride(result);
    if (small == NULL || small_stride <= 0) {
        cairo_surface_destroy(result);
        return NULL;
    }

    downscale(data, (size_t)width, (size_t)height, (size_t)stride,
              small, (size_t)small_width, (size_t)small_height, (size_t)small_stride,
              (size_t)factor);

    if (!blur_pixels((uint32_t *)(void *)small, (size_t)small_width, (size_t)small_height,
                     (size_t)small_stride / 4, (size_t)(radius / factor))) {
        /* Never hand out an unblurred copy of the screen. */
        cairo_surface_destroy(result);
        return NULL;
    }

    cairo_surface_mark_dirty(result);
    return result;
}
