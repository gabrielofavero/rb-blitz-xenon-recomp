/* The Store CRT has no console isatty import. Load FFmpeg's guarded
 * configuration first so log.c uses the Xbox setting below. */
#include "config.h"
#undef HAVE_ISATTY
#define HAVE_ISATTY 0
#include "libavutil/log.c"
