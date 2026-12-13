#ifndef WGF_API_H
#define WGF_API_H

/* WGF_API marks every public function as exported from the library.
 *
 * The library hides its symbols by default, and every public header includes this one. On Windows
 * the library is static and doesn't export anything, so WGF_API expands to nothing. libwgf's header
 * checks parse with WGF_API_PARSE defined, so they see the mark on every platform. */

#if defined(_WIN32) && defined(WGF_API_EXPORT) && !defined(WGF_API_PARSE)
#define WGF_API __declspec(dllexport) /* a DLL of libwgf's: the network listener's (libwgf/net/CMakeLists.txt) */
#elif defined(_WIN32) && !defined(WGF_API_PARSE)
#define WGF_API
#else
#define WGF_API __attribute__((visibility("default")))
#endif

/* WGF_API_CREATE marks a public call that returns a new reference to a resource (wgf_resource.h),
 * and WGF_API_RELEASE the call that releases one. They are the application's calls: the reference
 * a create returns is given to the resource owner where one is set (wgf_resource_set_owner).
 *
 * libwgf's own sources (WGF_LIBRARY) call each one's private function instead, so what the library
 * creates for itself is never an owner's; there, calling a marked function doesn't compile. The
 * header checks (WGF_API_PARSE) read a create's mark as an annotation, the one the API has. */
#if defined(WGF_API_PARSE)
#define WGF_API_CREATE WGF_API __attribute__((annotate("wgf_create")))
#define WGF_API_RELEASE WGF_API
#elif defined(WGF_LIBRARY) && defined(__clang__)
#define WGF_API_CREATE                                                                                                 \
    WGF_API __attribute__((unavailable("the application's create: inside libwgf, call its private function")))
#define WGF_API_RELEASE                                                                                                \
    WGF_API __attribute__((unavailable("the application's release: inside libwgf, wgf_core_priv_resource_release")))
#elif defined(WGF_LIBRARY) && defined(__GNUC__)
#define WGF_API_CREATE                                                                                                 \
    WGF_API __attribute__((error("the application's create: inside libwgf, call its private function")))
#define WGF_API_RELEASE                                                                                                \
    WGF_API __attribute__((error("the application's release: inside libwgf, wgf_core_priv_resource_release")))
#else
#define WGF_API_CREATE WGF_API
#define WGF_API_RELEASE WGF_API
#endif

/* An array the API accepts or fills contains 32-bit numbers, so every binding passes it as it is:
 * int and unsigned int are 32 bits wherever libwgf builds, and a target where they aren't stops
 * here. */
#ifndef __cplusplus
_Static_assert(sizeof(int) == 4 && sizeof(unsigned int) == 4 && sizeof(float) == 4,
               "libwgf's API needs a 32-bit int, unsigned int, and float");
#endif

#endif
