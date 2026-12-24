#ifndef WGF_NAV_CROWD_PRIV_H
#define WGF_NAV_CROWD_PRIV_H

#include <stdbool.h>

#ifdef __cplusplus
extern "C" {
#endif

/* What the agents' C (wgf_nav_agent.c) asks of DetourCrowd (wgf_nav_crowd.cpp), in C's types alone, as
 * wgf_nav_build_priv.h's: a crowd on one navmesh, stepped each tick from where its agents' bodies
 * are to the velocities they should have. */

/* A place on a navmesh: its polygon (Detour's reference, 0 for none), and the point on it. */
typedef struct wgf_nav_priv_place_t {
    unsigned int polygon;
    float at[3];
} wgf_nav_priv_place_t;

/* An agent in a crowd, as a step reads and writes it. */
typedef struct wgf_nav_priv_member_t {
    /* in */
    float feet[3]; /* where it stands, in the world */
    float speed;
    bool steered;              /* false: it moves by itself, and the crowd only predicts it */
    bool going;                /* it has a goal to walk to */
    bool patient;              /* it stands where the others leave it no way on, where it would creep */
    wgf_nav_priv_place_t goal;
    wgf_nav_priv_place_t target; /* where its goal is a place around, or the goal: held up, it looks for a way there */
    /* out */
    bool placed;       /* it is on the navmesh; otherwise not steered */
    float velocity[2]; /* across the ground, x and z, in the world */
    bool sees;         /* its target is a straight walk away on its own floor: it isn't held up on its way */
    /* the crowd's, retained from step to step; `id` -1 for one that isn't in the crowd */
    int id;
    bool asked;        /* the goal was given to the crowd */
    float planned[3];  /* the goal its path was last found to */
    float last[3];     /* its feet at the last step */
    float sight;       /* how far it looks for the others: less in a crowd; 0 not known yet */
    float slow;        /* the seconds the others have left it hardly any speed */
    float stuck;       /* the seconds it has gone far under its speed */
    float looked;      /* and those since it looked for another way, */
    float watched;     /* and since it looked whether it sees its target */
    bool turned;       /* it took another way, to its target: it stays with it */
} wgf_nav_priv_member_t;

/* A crowd of at most `capacity` agents of `radius` and `height` on `detour`'s navmesh; NULL where
 * there isn't memory for it. Freed before the navmesh is. */
void *wgf_nav_priv_crowd_make(void *detour, int capacity, float radius, float height);
void wgf_nav_priv_crowd_free(void *crowd);
int wgf_nav_priv_crowd_capacity(const void *crowd);

/* Steps the crowd's `count` members by `dt` seconds; a way counts `crowding` longer for each member
 * held up on it. */
void wgf_nav_priv_crowd_step(void *crowd, wgf_nav_priv_member_t **members, int count, float crowding, float dt);
/* Takes a member out of the crowd: its id is -1 again. */
void wgf_nav_priv_crowd_leave(void *crowd, wgf_nav_priv_member_t *member);

/* The place on the navmesh nearest `point`: within the agent's height above or below it and twice
 * its radius across, or 16 times that and 4 times the height where `far`. False for none. */
bool wgf_nav_priv_crowd_place(void *crowd, const float point[3], bool far, wgf_nav_priv_place_t *place);
/* The place reached walking straight from `from` toward `to`, stopped at the navmesh's edges. */
void wgf_nav_priv_crowd_along(void *crowd, const wgf_nav_priv_place_t *from, const float to[3],
                              wgf_nav_priv_place_t *place);

#ifdef __cplusplus
}
#endif

#endif
