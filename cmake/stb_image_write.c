/* SPDX-License-Identifier: MIT */
/* stb_image_write.c: stb_image_write's implementation, compiled once for grace-pictures (cmake/stb_image_write.cmake):
 * JPEG to a callback alone, no stdio, its functions static to this file but the one grace-pictures calls. */
#define STBI_WRITE_NO_STDIO
#define STB_IMAGE_WRITE_IMPLEMENTATION
#include "stb_image_write.h"
