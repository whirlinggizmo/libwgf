#include "wgf_rng.h"

#include <stdint.h>
#include <string.h>

#include "wgf_core_handle_priv.h"
#include "wgf_core_rng_priv.h"
#include "wgf_time.h"

/* Random numbers (wgf_rng.h): PCG32 (M. E. O'Neill, "PCG: A Family of Simple Fast
 * Space-Efficient Statistically Good Algorithms for Random Number Generation", 2014;
 * pcg32_random_r and pcg32_srandom_r of its minimal C version), with one fixed stream, so a
 * seed alone determines the sequence. The global generator and each of a game's own are
 * slots of one pool, the same steps on a state of their own. */

#define INCREMENT 1442695040888963407ull /* the stream: an odd constant, PCG's own default */

typedef struct pcg_t {
    uint64_t state;
    int seed;
} pcg_t;

/* The game's own; the pool also holds the global one, and slot 0, which isn't used. */
#define RNG_MAX 4096

static struct {
    bool ready;
    wgf_core_priv_handle_pool_t pool;
    pcg_t *generators;
    wgf_rng_t global;
} gp;

static uint32_t next(pcg_t *g)
{
    const uint64_t old = g->state;
    const uint32_t xorshifted = (uint32_t)(((old >> 18u) ^ old) >> 27u);
    const uint32_t rot = (uint32_t)(old >> 59u);
    g->state = old * 6364136223846793005ull + INCREMENT;
    return (xorshifted >> rot) | (xorshifted << ((32u - rot) & 31u));
}

static void seed_of(pcg_t *g, int seed)
{
    g->seed = seed;
    g->state = 0u;
    next(g);
    g->state += (uint64_t)(uint32_t)seed;
    next(g);
}

static float float_of(pcg_t *g)
{
    return (float)(next(g) >> 8) * (1.0f / 16777216.0f); /* 24 bits: every float in [0, 1) equally spaced */
}

static float range_of(pcg_t *g, float min, float max)
{
    float r;
    if (max < min) {
        const float swap = min;
        min = max;
        max = swap;
    }
    r = min + (max - min) * float_of(g);
    return r < max ? r : min; /* rounding can't reach max */
}

static int int_of(pcg_t *g, int min, int max)
{
    uint64_t span;
    uint32_t limit, r;
    if (max < min) {
        const int swap = min;
        min = max;
        max = swap;
    }
    span = (uint64_t)((int64_t)max - (int64_t)min) + 1u;
    if (span > 0xFFFFFFFFull) return (int)((int64_t)min + (int64_t)next(g)); /* the whole range of int */
    /* drop the top of the range that would favour the low numbers (Lemire's rejection) */
    limit = (uint32_t)((0x100000000ull - span) % span);
    do {
        r = next(g);
    } while (r < limit);
    return (int)((int64_t)min + (int64_t)(r % (uint32_t)span));
}

/* Fisher-Yates, from the end. */
static int shuffle_of(pcg_t *g, int *values, int count)
{
    int i;
    if (values == NULL || count <= 0) return 0;
    for (i = count - 1; i > 0; i--) {
        const int j = int_of(g, 0, i), swap = values[i];
        values[i] = values[j];
        values[j] = swap;
    }
    return count;
}

static bool ready(void);

static pcg_t *rng_of_at(wgf_rng_t rng, const char *caller)
{
    uint16_t index;
    if (!ready() || !wgf_core_priv_handle_pool_resolve_at(&gp.pool, rng, &index, caller)) return NULL;
    return &gp.generators[index];
}
#define rng_of(rng) rng_of_at((rng), WGF_CORE_PRIV_CALLER)

static wgf_rng_t create_of(int seed)
{
    wgf_rng_t rng;
    pcg_t *g;
    if (!ready()) return 0;
    rng = wgf_core_priv_handle_pool_alloc(&gp.pool);
    g = rng_of(rng);
    if (g == NULL) return 0;
    seed_of(g, seed);
    return rng;
}

/* The pool and the global generator, made on first use: a generator is created, and the global
   one drawn from, before the library starts as after (a binding's module, a test's main). */
static bool ready(void)
{
    double now;
    if (gp.ready) return true;
    gp.ready = wgf_core_priv_handle_pool_init(&gp.pool, WGF_CORE_PRIV_HANDLE_KIND_RNG, (void **)&gp.generators,
                                              sizeof(pcg_t), 16, RNG_MAX + 2);
    if (!gp.ready) return false;
    /* the clock's fraction of a second, so two runs differ; an autopilot sets its own */
    now = wgf_time_get_seconds();
    gp.global = create_of((int)(uint32_t)((now - (double)(int64_t)now) * 4294967296.0) ^ (int)0x5eed5eed);
    return true;
}

void wgf_core_priv_rng_init(void)
{
    (void)ready();
}

void wgf_core_priv_rng_shutdown(void)
{
    if (gp.ready) wgf_core_priv_handle_pool_destroy(&gp.pool);
    memset(&gp, 0, sizeof(gp));
}

wgf_rng_t wgf_rng_create(int seed)
{
    return create_of(seed);
}

bool wgf_rng_destroy(wgf_rng_t rng)
{
    if (rng_of(rng) == NULL || rng == gp.global) return false;
    return wgf_core_priv_handle_pool_free(&gp.pool, rng);
}

wgf_rng_t wgf_rng_get_global(void)
{
    return ready() ? gp.global : 0;
}

bool wgf_rng_set_seed(wgf_rng_t rng, int seed)
{
    pcg_t *g = rng_of(rng);
    if (g == NULL) return false;
    seed_of(g, seed);
    return true;
}

int wgf_rng_get_seed(wgf_rng_t rng)
{
    const pcg_t *g = rng_of(rng);
    return g != NULL ? g->seed : 0;
}

float wgf_rng_next_float(wgf_rng_t rng)
{
    pcg_t *g = rng_of(rng);
    return g != NULL ? float_of(g) : 0.0f;
}

float wgf_rng_next_range(wgf_rng_t rng, float min, float max)
{
    pcg_t *g = rng_of(rng);
    return g != NULL ? range_of(g, min, max) : 0.0f;
}

int wgf_rng_next_int(wgf_rng_t rng, int min, int max)
{
    pcg_t *g = rng_of(rng);
    return g != NULL ? int_of(g, min, max) : 0;
}

int wgf_rng_shuffle(wgf_rng_t rng, int *values, int count)
{
    pcg_t *g = rng_of(rng);
    return g != NULL ? shuffle_of(g, values, count) : 0;
}
