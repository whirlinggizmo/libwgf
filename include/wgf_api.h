#ifndef WGF_API_H
#define WGF_API_H

/* WGF_API marks every public function as exported from the library.
 *
 * The library hides its symbols by default, and every public header includes this one.
 * On Windows the library is static and doesn't export anything, so WGF_API expands to nothing.
 * tools/headers.py parses with WGF_API_PARSE defined, so it sees the mark on every
 * platform. */

#if defined(_WIN32) && !defined(WGF_API_PARSE)
#define WGF_API
#else
#define WGF_API __attribute__((visibility("default")))
#endif

/* An array the API takes or fills holds 32-bit numbers, so every binding passes it as it is
 * (CONVENTIONS.md, "Public API"): int and unsigned int are 32 bits wherever libwgf builds, and
 * a target where they aren't stops here. */
#ifndef __cplusplus
_Static_assert(sizeof(int) == 4 && sizeof(unsigned int) == 4 && sizeof(float) == 4,
               "libwgf's API needs a 32-bit int, unsigned int, and float");
#endif

#endif
