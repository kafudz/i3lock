#ifndef _IMAGE_H
#define _IMAGE_H

#include <stdbool.h>
#include <stdint.h>

#include <cairo.h>

/*
 * Loads a background image. If raw_format is non-NULL, the file is interpreted
 * as a raw image with the given <width>x<height>:<pixfmt> specification.
 * Otherwise the file must be a PNG. Returns NULL on error.
 */
cairo_surface_t *load_image(const char *path, const char *raw_format);

/*
 * Renders the color and the optional image (tiled if requested) into a new
 * screen sized image surface. Returns NULL on error.
 */
cairo_surface_t *compose_background(cairo_surface_t *img, bool tile, const char *color, const uint32_t *resolution);

#endif
