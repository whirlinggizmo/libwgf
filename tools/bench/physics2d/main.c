#include <math.h>
#include <stdbool.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "wgf_actor.h"
#include "wgf_app.h"
#include "wgf_arcade2d.h"
#include "wgf_arcade3d.h"
#include "wgf_body2d.h"
#include "wgf_component.h"
#include "wgf_loop.h"
#include "wgf_physics2d.h"
#include "wgf_layer2d.h"
#include "wgf_world.h"

/* The 2D physics benchmark (tools/bench/measure_physics2d.py runs it): what a mover and a crate
 * cost in time. One row a run, named by its argument (`--list` prints them):
 *
 *   movers-arcade-N     N movers on the arcade body (wgf_arcade2d.h), on a level of tiles: a grid
 *                       of solid cells
 *   movers-character-N  the same N movers as physics2d's characters (wgf_body2d.h), on the same
 *                       level as static boxes, one for each run of solid cells in a row
 *   movers-arcade3d-N   the same N movers on the 3D arcade body (wgf_arcade3d.h), y up, on the
 *                       same level as a grid of cubes, DEPTH rows deep along z, each row the
 *                       level's; they run along x, in the middle row
 *   pile-N              N crates, dynamic boxes, dropped into a bin and settling
 *
 * Each mover runs one way, turns back where it stopped moving, and jumps now and then, the same
 * for both kinds, from the same random numbers. Movers don't meet each other, as arcade bodies
 * don't. A row's time is the frames' own cost (wgf_loop_get_frame_cost: the tick, its systems
 * and parts, physics among them) over the movers or crates, in nanoseconds one a tick. A pile is
 * measured from its drop until every crate is asleep, and its row reports that tick (settled; 0
 * if not by its end, and then measured to its end).
 *
 * Flown by an autopilot (measure_physics2d.py writes one), so each frame is one tick and
 * doesn't wait for a display. Each line it prints is "bench_physics2d: <row> key=value ...". */

#define COLUMNS 64
#define ROWS 20
#define CELL 32.0f
#define WARM 60       /* frames before measuring: movers landed and running */
#define MEASURED 600  /* frames measured: ten seconds */
#define RUN 200.0f
#define JUMP 560.0f
#define GRAVITY 1400.0f
#define CRATE 28.0f
#define DEPTH 4 /* the 3D level's rows along z */

typedef enum kind_t { ARCADE, CHARACTER, ARCADE3D, PILE } kind_t;

typedef struct row_t {
    const char *name;
    kind_t kind;
    int count;
} row_t;

static const row_t rows[] = {
    {"movers-arcade-100", ARCADE, 100},        {"movers-character-100", CHARACTER, 100},
    {"movers-arcade-1000", ARCADE, 1000},      {"movers-character-1000", CHARACTER, 1000},
    {"movers-arcade3d-100", ARCADE3D, 100},    {"movers-arcade3d-1000", ARCADE3D, 1000},
    {"pile-250", PILE, 250},                   {"pile-1000", PILE, 1000},
};

typedef struct mover_t {
    wgf_actor_t actor;
    float facing, until_jump, since_check, checked_x;
} mover_t;

static struct {
    const row_t *row;
    wgf_actor_t layer;
    int cells[ROWS * COLUMNS];
    int cubes[ROWS * COLUMNS * DEPTH]; /* the 3D level: levels up y, rows along z, columns along x */
    mover_t *movers;
    wgf_actor_t *crates;
    int frame, settled, costed;
    double cost;
    int events[4 * 4096];
} bench;

static float random_between(float low, float high)
{
    return low + (high - low) * (float)rand() / (float)RAND_MAX;
}

/* The level: walls, a floor, and ledges of 4 to 12 cells, every third row, staggered; a pile's
 * bin without the ledges. */
static void level(bool ledges)
{
    int r, c;
    for (r = 0; r < ROWS; r++) {
        for (c = 0; c < COLUMNS; c++) {
            const bool wall = r == 0 || r == ROWS - 1 || c == 0 || c == COLUMNS - 1;
            const bool ledge = ledges && r % 3 == 1 && r > 2 && r < ROWS - 2 && (c + r * 5) % 16 < 4 + (r % 9);
            bench.cells[r * COLUMNS + c] = wall || ledge;
        }
    }
}

static float left(void)
{
    return -COLUMNS * CELL / 2;
}

static float top(void)
{
    return -ROWS * CELL / 2;
}

/* The level as a grid of cubes for the 3D arcade body: its row r a level up from the bottom
 * (y up), each of its DEPTH rows along z the same. */
static void level_cubes(void)
{
    int r, c, z;
    for (r = 0; r < ROWS; r++) {
        for (z = 0; z < DEPTH; z++) {
            for (c = 0; c < COLUMNS; c++) {
                bench.cubes[((ROWS - 1 - r) * DEPTH + z) * COLUMNS + c] = bench.cells[r * COLUMNS + c];
            }
        }
    }
    wgf_arcade3d_set_grid(bench.layer, bench.cubes, ROWS * COLUMNS * DEPTH, COLUMNS, DEPTH, CELL, left(), 0, 0);
}

/* The level as static boxes: one for each run of solid cells in a row. */
static void level_bodies(void)
{
    int r, c, start;
    for (r = 0; r < ROWS; r++) {
        for (c = 0; c < COLUMNS; c = start + 1) {
            wgf_actor_t box;
            start = c;
            if (!bench.cells[r * COLUMNS + c]) continue;
            while (start + 1 < COLUMNS && bench.cells[r * COLUMNS + start + 1]) start++;
            box = wgf_actor_create();
            wgf_actor_set_parent(box, bench.layer);
            wgf_actor_set_position(box, left() + ((float)c + (float)(start - c + 1) / 2) * CELL,
                                   top() + ((float)r + 0.5f) * CELL, 0);
            wgf_actor_add_component(box, WGF_COMPONENT_BODY2D);
            wgf_body2d_set_shape(box, WGF_BODY2D_SHAPE_BOX, (float)(start - c + 1) * CELL, CELL);
            wgf_body2d_set_type(box, WGF_BODY2D_TYPE_STATIC);
        }
    }
}

static void movers(kind_t kind, int count)
{
    int i;
    bench.movers = (mover_t *)calloc((size_t)count, sizeof(mover_t));
    for (i = 0; i < count; i++) {
        mover_t *m = &bench.movers[i];
        const wgf_actor_t actor = wgf_actor_create();
        const float x = random_between(left() + 2 * CELL, -left() - 2 * CELL);
        wgf_actor_set_parent(actor, bench.layer);
        wgf_actor_set_position(actor, x, top() + 1.6f * CELL, 0);
        if (kind == ARCADE3D) { /* y up: as high as the others, in the middle row */
            wgf_actor_set_position(actor, x, (ROWS - 1.6f) * CELL, DEPTH * CELL / 2);
            wgf_actor_add_component(actor, WGF_COMPONENT_ARCADE3D);
            wgf_arcade3d_set_size(actor, 20, 28, 20);
            wgf_arcade3d_set_gravity(actor, GRAVITY);
            wgf_arcade3d_set_max_fall_speed(actor, 900);
        } else if (kind == ARCADE) {
            wgf_actor_add_component(actor, WGF_COMPONENT_ARCADE2D);
            wgf_arcade2d_set_size(actor, 20, 28);
            wgf_arcade2d_set_gravity(actor, GRAVITY);
            wgf_arcade2d_set_max_fall_speed(actor, 900);
        } else {
            wgf_actor_add_component(actor, WGF_COMPONENT_BODY2D);
            wgf_body2d_set_shape(actor, WGF_BODY2D_SHAPE_CAPSULE, 10, 28);
            wgf_body2d_set_type(actor, WGF_BODY2D_TYPE_CHARACTER);
            wgf_body2d_set_collision_layer(actor, 2);
            wgf_body2d_set_collision_mask(actor, 1); /* the level, not each other */
        }
        m->actor = actor;
        m->facing = rand() % 2 ? 1.0f : -1.0f;
        m->until_jump = random_between(0.5f, 2.5f);
        m->checked_x = x;
    }
}

static void pile(int count)
{
    const int across = 56; /* 1,000 in 18 rows, below the ceiling */
    int i;
    bench.crates = (wgf_actor_t *)calloc((size_t)count, sizeof(wgf_actor_t));
    for (i = 0; i < count; i++) {
        const wgf_actor_t crate = wgf_actor_create();
        const int column = i % across, row = i / across;
        wgf_actor_set_parent(crate, bench.layer);
        wgf_actor_set_position(crate, left() + 2 * CELL + (float)column * (CRATE + 4) + (float)(row % 2) * 8,
                               -top() - 1.5f * CELL - (float)row * (CRATE + 3), 0);
        wgf_actor_set_rotation(crate, 0, 0, (float)((i * 7919) % 401 - 200) / 1000); /* -0.2 to 0.2 */
        wgf_actor_add_component(crate, WGF_COMPONENT_BODY2D);
        wgf_body2d_set_shape(crate, WGF_BODY2D_SHAPE_BOX, CRATE, CRATE);
        wgf_body2d_set_type(crate, WGF_BODY2D_TYPE_DYNAMIC);
        bench.crates[i] = crate;
    }
}

static void init(void *user)
{
    const row_t *row = bench.row;
    (void)user;
    srand(1);
    bench.layer = wgf_layer2d_create();
    level(row->kind != PILE);
    if (row->kind == ARCADE) {
        wgf_arcade2d_set_grid(bench.layer, bench.cells, ROWS * COLUMNS, COLUMNS, CELL, left(), top());
    } else if (row->kind == ARCADE3D) {
        level_cubes();
    } else {
        wgf_physics2d_set_units_per_meter(32);
        wgf_physics2d_set_gravity(0, GRAVITY);
        level_bodies();
    }
    if (row->kind == PILE) {
        pile(row->count);
    } else {
        movers(row->kind, row->count);
    }
}

/* Whether a mover is standing, on whichever body it has. */
static bool grounded_now(wgf_actor_t actor)
{
    switch (bench.row->kind) {
        case ARCADE: return wgf_arcade2d_is_grounded(actor);
        case ARCADE3D: return wgf_arcade3d_is_grounded(actor);
        default: return wgf_body2d_is_grounded(actor);
    }
}

static void steer(mover_t *m, float dt)
{
    const kind_t kind = bench.row->kind;
    const float x = wgf_actor_get_position(m->actor).x;
    const float vy = kind == ARCADE     ? wgf_arcade2d_get_velocity(m->actor).y
                     : kind == ARCADE3D ? wgf_arcade3d_get_velocity(m->actor).y
                                        : wgf_body2d_get_velocity(m->actor).y;
    const bool grounded = grounded_now(m->actor);
    float jump = vy;
    m->since_check += dt;
    m->until_jump -= dt;
    if (m->since_check >= 0.25f) { /* turned back where it stopped moving */
        if (fabsf(x - m->checked_x) < RUN * m->since_check * 0.25f) m->facing = -m->facing;
        m->checked_x = x;
        m->since_check = 0;
    }
    if (m->until_jump <= 0 && grounded) {
        jump = kind == ARCADE3D ? JUMP : -JUMP; /* up: -y in 2D, +y in 3D */
        m->until_jump = random_between(0.5f, 2.5f);
    }
    if (kind == ARCADE) {
        wgf_arcade2d_set_velocity(m->actor, RUN * m->facing, jump);
    } else if (kind == ARCADE3D) {
        wgf_arcade3d_set_velocity(m->actor, RUN * m->facing, jump, 0);
    } else {
        wgf_body2d_set_velocity(m->actor, RUN * m->facing, jump);
    }
}

static void tick(void *user)
{
    const float dt = wgf_loop_get_tick_delta_time();
    int i;
    (void)user;
    if (bench.row->kind == PILE) {
        bool asleep = true;
        for (i = 0; i < bench.row->count && asleep; i++) asleep = wgf_body2d_is_sleeping(bench.crates[i]);
        if (asleep && bench.settled == 0 && bench.frame > 1) bench.settled = bench.frame;
        return;
    }
    for (i = 0; i < bench.row->count; i++) steer(&bench.movers[i], dt);
}

static void frame(void *user)
{
    const row_t *row = bench.row;
    const int warm = row->kind == PILE ? 1 : WARM; /* a pile measured from its drop */
    (void)user;
    while (wgf_world_pop_events(bench.events, (int)(sizeof(bench.events) / sizeof(bench.events[0]))) > 0) {
        /* a binding consumes them each frame: so does this */
    }
    if (bench.frame > warm && (row->kind != PILE || bench.settled == 0)) { /* a pile until it sleeps */
        bench.cost += wgf_loop_get_frame_cost(); /* the frame before this one's */
        bench.costed++;
    }
    if (++bench.frame == warm + MEASURED + 1) {
        int grounded = 0, i;
        for (i = 0; row->kind != PILE && i < row->count; i++) grounded += grounded_now(bench.movers[i].actor);
        printf("bench_physics2d: %s count=%d ns=%.2f ms=%.4f", row->name, row->count,
               bench.cost / bench.costed / row->count * 1e9, bench.cost / bench.costed * 1e3);
        if (row->kind == PILE) {
            printf(" settled=%d\n", bench.settled);
        } else {
            printf(" grounded=%d\n", grounded);
        }
        fflush(stdout);
        wgf_app_quit();
    }
}

int main(int argc, char **argv)
{
    size_t i;
    if (argc == 2 && strcmp(argv[1], "--list") == 0) {
        for (i = 0; i < sizeof(rows) / sizeof(rows[0]); i++) printf("%s\n", rows[i].name);
        return 0;
    }
    for (i = 0; argc == 2 && i < sizeof(rows) / sizeof(rows[0]); i++) {
        if (strcmp(argv[1], rows[i].name) == 0) bench.row = &rows[i];
    }
    if (bench.row == NULL) {
        fprintf(stderr, "usage: bench_physics2d --list | <row>\n");
        return 2;
    }
    wgf_loop_set_tick_rate(60);
    wgf_app_enable_autopilot(); /* flown a tick a frame (tools/bench/measure_physics2d.py) */
    wgf_app_enable_arcade2d();
    wgf_app_enable_arcade3d();
    wgf_app_enable_physics2d();
    return wgf_app_run(init, tick, frame, NULL, NULL) ? 0 : 1;
}
