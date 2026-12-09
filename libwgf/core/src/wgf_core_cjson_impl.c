/* cJSON, compiled once for core (wgf_core_json.c's wrapper): vendored code, compiled as it
 * comes. */
#include <stdarg.h>
#include <stdio.h>  /* declared before the names are taken below */
#include <stdlib.h> /* declared before the name is taken below */

#include "wgf_core_format_priv.h"

/* its numbers read by core's reader, not the C library's strtod (wgf_core_format_priv.h) */
#define strtod(text, end) wgf_core_priv_parse_double(text, end)

/* What it prints is formatted by core's too, not the C library's sprintf, and the number it
 * reads back to test a print by core's reader, not sscanf: a value printed (a Tiled map's
 * object property) would otherwise link the C library's printf and scanf. Its sprintf writes a
 * number (a buffer of 26 bytes), its version, and a "uXXXX" escape; 26 bounds each. */
static int cjson_format(char *out, const char *format, ...)
{
    va_list args;
    int length;
    va_start(args, format);
    length = wgf_core_priv_vformat(out, 26, format, args);
    va_end(args);
    return length;
}

/* sscanf(text, "%lg", &number), its one use: 1 when `text` begins with a number. */
static int cjson_scan_double(const char *text, double *number)
{
    char *end = NULL;
    *number = wgf_core_priv_parse_double(text, &end);
    return end != text ? 1 : 0;
}

#undef sprintf
#undef sscanf
#define sprintf cjson_format
#define sscanf(text, pattern, number) cjson_scan_double(text, number)

#include "cJSON.c"
