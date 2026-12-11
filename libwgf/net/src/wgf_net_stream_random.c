#define _POSIX_C_SOURCE 200809L /* O_CLOEXEC, under strict C11 */
#include "wgf_net_stream_priv.h"

#include <fcntl.h>
#include <unistd.h>

/* The system's random bytes, POSIX's way. */
bool wgf_net_priv_stream_random(unsigned char *out, size_t size)
{
    const int file = open("/dev/urandom", O_RDONLY | O_CLOEXEC);
    bool ok = file >= 0;
    while (ok && size > 0) {
        const ssize_t got = read(file, out, size);
        ok = got > 0;
        if (ok) {
            out += got;
            size -= (size_t)got;
        }
    }
    if (file >= 0) close(file);
    return ok;
}
