#ifndef WGF_CORE_TIME_PRIV_H
#define WGF_CORE_TIME_PRIV_H

/* The clock wgf_time_get_seconds reads, started and stopped with core. */
void wgf_core_priv_time_init(void);
void wgf_core_priv_time_deinit(void);

/* Seconds on a clock that only moves forward, whether or not core is started: for what times
 * itself without libwgf's frame (net's clients advanced by wgf_net_update). The main thread's. */
double wgf_core_priv_time_monotonic(void);

#endif
