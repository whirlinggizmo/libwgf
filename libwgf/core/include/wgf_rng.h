#ifndef WGF_RNG_H
#define WGF_RNG_H

#include <stdbool.h>

#include "wgf.h"
#include "wgf_handle.h"

#ifdef __cplusplus
extern "C" {
#endif

/* Random numbers from seeded generators, so a run can be repeated.
 *
 * A generator is a sequence of numbers that starts from a seed. The same seed yields the
 * same numbers in the same order on every platform. Each generator is PCG32, O'Neill's
 * permuted congruential generator.
 *
 * The global generator (WGF_RNG_GLOBAL) is the application's sequence. It is made when
 * the library starts and seeded from the clock, unless an autopilot run sets the seed with
 * its `seed` line. So an autopilot run is the same run everywhere. Simulation that must
 * replay draws from it. Effects that only look random, such as a particle's spin, may
 * draw from it too.
 *
 * A game makes its own generator for a part of the game that should draw its own numbers,
 * such as a world's layout. Then the global sequence stays the game's.
 *
 * A draw is `next_`: it moves the sequence on. A `get_` call only reads. */

/* A generator: a handle of kind "core.rng". */
typedef wgf_handle_t wgf_rng_t;

/* Creates a generator seeded with `seed`.
 *
 * Returns 0 if there are already 4096 generators of the game's own. */
WGF_API wgf_rng_t wgf_rng_create(int seed);
/* Destroys a generator. Returns false for the global generator, which isn't destroyed,
 * and for a handle that isn't a generator. */
WGF_API bool wgf_rng_destroy(wgf_rng_t rng);
/* Returns the global generator, the application's sequence. Returns 0 before the library
 * starts. */
WGF_API wgf_rng_t wgf_rng_get_global(void);
#define WGF_RNG_GLOBAL wgf_rng_get_global()

/* Sets or gets a generator's seed. The setter starts its sequence again from `seed`. The
 * getter returns the seed it last started from. A seed's sequence is the same everywhere.
 *
 * Returns false (or 0) for a handle that isn't a generator. */
WGF_API bool wgf_rng_set_seed(wgf_rng_t rng, int seed);
WGF_API int wgf_rng_get_seed(wgf_rng_t rng);

/* Returns the next number, from 0 up to but not including 1.
 *
 * Returns 0 for a handle that isn't a generator. */
WGF_API float wgf_rng_next_float(wgf_rng_t rng);
/* Returns the next number from `min` up to but not including `max`.
 *
 * Returns `min` if they are equal. If `max` is less than `min`, they are swapped. Returns 0
 * for a handle that isn't a generator. */
WGF_API float wgf_rng_next_range(wgf_rng_t rng, float min, float max);
/* Returns the next whole number from `min` to `max`, both included, each equally likely.
 *
 * If `max` is less than `min`, they are swapped. Returns 0 for a handle that isn't a
 * generator. */
WGF_API int wgf_rng_next_int(wgf_rng_t rng, int min, int max);
/* Shuffles the `count` numbers in `values` into a random order, each order equally likely,
 * such as for a deck of cards or a bag of pieces.
 *
 * Returns how many were shuffled. Returns 0 if `values` is NULL, and for a handle that
 * isn't a generator. */
WGF_API int wgf_rng_shuffle(wgf_rng_t rng, int *values, int count);

#ifdef __cplusplus
}
#endif

#endif
