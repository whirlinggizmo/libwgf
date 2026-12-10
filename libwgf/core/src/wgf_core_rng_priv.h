#ifndef WGF_CORE_RNG_PRIV_H
#define WGF_CORE_RNG_PRIV_H

/* The generators' pool made, and the global generator seeded from the clock, as core starts
 * (wgf_rng.h). */
void wgf_core_priv_rng_init(void);
/* Every generator let go of, the global one included, as core stops. */
void wgf_core_priv_rng_shutdown(void);

#endif
