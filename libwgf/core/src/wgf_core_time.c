#include "wgf_time.h"

#include <stdbool.h>
#include <stdint.h>

#include "sokol_time.h"
#include "wgf_core_time_priv.h"

static bool time_running;
static bool time_setup; /* sokol_time's, once: setting it up again would move what stm_now counts from */
static uint64_t time_start;

static void setup(void)
{
    if (!time_setup) {
        stm_setup();
        time_setup = true;
    }
}

void wgf_core_priv_time_init(void)
{
    setup();
    time_start = stm_now();
    time_running = true;
}

double wgf_core_priv_time_monotonic(void)
{
    setup();
    return stm_sec(stm_now());
}

void wgf_core_priv_time_deinit(void)
{
    time_running = false;
}

double wgf_time_get_seconds(void)
{
    return time_running ? stm_sec(stm_since(time_start)) : 0.0;
}
