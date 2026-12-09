// Blend2D は <blend2d/blend2d.h> だけを include するのを期待しているので、
// IWYU が変に include しないようにするために Blend2D のヘッダを
// export しておく

// IWYU pragma: begin_exports
#include <blend2d/blend2d.h>
#include <blend2d/core/api.h>
#include <blend2d/core/array.h>
#include <blend2d/core/context.h>
#include <blend2d/core/font.h>
#include <blend2d/core/fontdata.h>
#include <blend2d/core/fontface.h>
#include <blend2d/core/format.h>
#include <blend2d/core/geometry.h>
#include <blend2d/core/image.h>
#include <blend2d/core/rgba.h>
// IWYU pragma: end_exports
