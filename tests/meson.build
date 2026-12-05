test_util = executable(
  'test_util',
  'test_util.c',
  '../util.c',
  include_directories: inc,
  dependencies: [config_h],
)
test('util', test_util)

test_password = executable(
  'test_password',
  'test_password.c',
  '../password.c',
  '../util.c',
  include_directories: inc,
  dependencies: [config_h],
)
test('password', test_password)

test_image = executable(
  'test_image',
  'test_image.c',
  '../image.c',
  '../util.c',
  include_directories: inc,
  dependencies: [config_h, cairo_dep],
)
test('image', test_image)

test_blur = executable(
  'test_blur',
  'test_blur.c',
  '../blur.c',
  '../throttle.c',
  '../util.c',
  include_directories: inc,
  dependencies: [config_h, cairo_dep],
)
test('blur', test_blur)

# Renders the lock screen overlays; pass a file name to save a preview.
test_render = executable(
  'test_render',
  'test_render.c',
  '../blur.c',
  '../image.c',
  '../indicator_draw.c',
  '../util.c',
  include_directories: inc,
  dependencies: [config_h, cairo_dep, m_dep],
)
test('render', test_render)
