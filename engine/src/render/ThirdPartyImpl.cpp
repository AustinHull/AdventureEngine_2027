// Single translation unit that compiles the header-only third-party libraries.

#define VMA_IMPLEMENTATION
#include "adventure/render/Vma.h"

#define STB_IMAGE_IMPLEMENTATION
#include <stb_image.h>

#define STB_IMAGE_WRITE_IMPLEMENTATION
#include <stb_image_write.h>
