#include <stdbool.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>

#include "blur.h"
#include "throttle.h"
#include "util.h"

static int failures = 0;

static void check(bool condition, const char *message) {
    if (!condition) {
        fprintf(stderr, "FAIL: %s\n", message);
        failures++;
    }
}

/* Blurs a heap buffer of exactly the needed size, so that ASan sees any
 * out-of-bounds access. */
static void check_size(size_t width, size_t height, size_t radius) {
    uint32_t *pixels = malloc(width * height * sizeof(uint32_t));
    if (pixels == NULL) {
        check(false, "malloc");
        return;
    }
    for (size_t i = 0; i < width * height; i++) {
        pixels[i] = 0x336699;
    }
    check(blur_pixels(pixels, width, height, width, radius), "blur succeeds");
    for (size_t i = 0; i < width * height; i++) {
        if (pixels[i] != 0x336699) {
            check(false, "a uniform image stays unchanged");
            break;
        }
    }
    free(pixels);
}

int main(void) {
    const size_t sizes[] = {1, 2, 3, 7, 64};
    const size_t radii[] = {0, 1, 2, 5, 63, 64, BLUR_RADIUS_MAX};
    for (size_t w = 0; w < sizeof(sizes) / sizeof(sizes[0]); w++) {
        for (size_t h = 0; h < sizeof(sizes) / sizeof(sizes[0]); h++) {
            for (size_t r = 0; r < sizeof(radii) / sizeof(radii[0]); r++) {
                check_size(sizes[w], sizes[h], radii[r]);
            }
        }
    }

    uint32_t dot[9 * 9] = {0};
    dot[4 * 9 + 4] = 0xffffff;
    check(blur_pixels(dot, 9, 9, 9, 1), "blur a single dot");
    check((dot[4 * 9 + 4] & 0xff) < 0xff, "the center gets darker");
    check((dot[4 * 9 + 5] & 0xff) > 0, "the light spreads");
    check(dot[4 * 9 + 3] == dot[4 * 9 + 5] && dot[3 * 9 + 4] == dot[5 * 9 + 4], "blur is symmetric");

    check(!blur_pixels(NULL, 1, 1, 1, 1), "reject NULL");
    check(!blur_pixels(dot, 9, 9, 8, 1), "reject a short stride");
    check(!blur_pixels(dot, 9, 9, 9, BLUR_RADIUS_MAX + 1), "reject a huge radius");

    const int dims[][2] = {{1, 1}, {3, 5}, {101, 57}};
    const int surface_radii[] = {1, 3, 24, BLUR_RADIUS_MAX};
    for (size_t i = 0; i < 3; i++) {
        cairo_surface_t *source = cairo_image_surface_create(CAIRO_FORMAT_RGB24, dims[i][0], dims[i][1]);
        for (size_t r = 0; r < 4; r++) {
            cairo_surface_t *result = blur_surface(source, surface_radii[r]);
            check(result != NULL, "blur_surface handles odd sizes");
            if (result != NULL) {
                cairo_surface_destroy(result);
            }
        }
        check(blur_surface(source, 0) == NULL, "blur_surface rejects radius 0");
        cairo_surface_destroy(source);
    }
    check(blur_surface(NULL, 5) == NULL, "blur_surface rejects NULL");

    int value = 0;
    check(parse_int_range("24", 1, 200, &value) && value == 24, "parse_int_range parses");
    check(!parse_int_range("0", 1, 200, &value), "parse_int_range rejects below minimum");
    check(!parse_int_range("201", 1, 200, &value), "parse_int_range rejects above maximum");
    check(!parse_int_range("12px", 1, 200, &value), "parse_int_range rejects trailing data");
    check(!parse_int_range("", 1, 200, &value), "parse_int_range rejects empty input");
    check(!parse_int_range("99999999999999999999", 1, 200, &value), "parse_int_range rejects overflow");

    throttle_t throttle = {.window = 1.0, .limit = 3};
    double retry_in = 0;
    for (int i = 0; i < 3; i++) {
        check(throttle_allow(&throttle, 10.0, &retry_in), "throttle allows up to the limit");
    }
    check(!throttle_allow(&throttle, 10.25, &retry_in), "throttle blocks above the limit");
    check(retry_in > 0.74 && retry_in < 0.76, "throttle reports the remaining time");
    check(throttle_allow(&throttle, 11.0, &retry_in), "throttle opens a new window");

    return failures == 0 ? EXIT_SUCCESS : EXIT_FAILURE;
}
