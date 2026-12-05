#ifndef _BLUR_H
#define _BLUR_H

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#include <cairo.h>

#define BLUR_RADIUS_DEFAULT 40
/* Opacity of the dark layer painted over the blurred background. */
#define BLUR_DIM 0.50
#define BLUR_RADIUS_MAX 200

/*
 * Blurs a 32-bit xRGB buffer in place using three box-blur passes in each
 * direction, which closely approximates a gaussian blur. The run time does not
 * depend on the radius. stride is given in pixels.
 */
bool blur_pixels(uint32_t *pixels, size_t width, size_t height, size_t stride, size_t radius);

/*
 * Creates a downscaled and blurred copy of a cairo image surface (RGB24 or
 * ARGB32). radius is given in pixels of the source image. The caller scales the
 * result back up when painting and owns the returned surface. Returns NULL on
 * error.
 */
cairo_surface_t *blur_surface(cairo_surface_t *source, int radius);

#endif
