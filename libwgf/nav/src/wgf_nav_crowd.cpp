// DetourCrowd's agents (wgf_nav_crowd_priv.h). DetourCrowd moves its agents itself; here a body moves each
// one, so a step puts every agent where its body is, updates the crowd, and returns the way each was moved
// as a velocity for its body.

#include <math.h>
#include <new>

#include "DetourAlloc.h"
#include "DetourCommon.h"
#include "DetourCrowd.h"
#include "wgf_nav_build_priv.h"
#include "wgf_nav_crowd_priv.h"

namespace {

const float kQuick = 8.0f;    // an agent comes up to its speed in 1 / this seconds
const float kFollow = 0.05f;  // a goal moved this much of the way there: the path's end moved with it
const float kReplan = 0.25f;  // a goal moved this much of the way there: the path found again
const float kCreep = 0.15f;   // a patient agent left less than this of its speed by the others stands
const float kPatience = 0.25f; // once it has been for this many seconds: it comes up to its speed from slower
const float kStill = 0.02f;   // a standing agent pushed slower than this, in units a second, stands

struct Crowd {
    dtCrowd crowd;
    int capacity;
    float radius, height;
};

float across(const float a[3], const float b[3])
{
    return dtVdist2D(a, b);
}

const dtQueryFilter *filter_of(Crowd *c)
{
    return c->crowd.getFilter(0);
}

// DetourCrowd's own query, const to the outside: its corridors' calls accept only one that isn't
dtNavMeshQuery *query_of(Crowd *c)
{
    return const_cast<dtNavMeshQuery *>(c->crowd.getNavMeshQuery());
}

bool nearest(Crowd *c, const float point[3], const float reach[3], wgf_nav_priv_place_t *place)
{
    dtPolyRef polygon = 0;
    float at[3];
    if (dtStatusFailed(query_of(c)->findNearestPoly(point, reach, filter_of(c), &polygon, at)) || polygon == 0) {
        return false;
    }
    place->polygon = polygon;
    dtVcopy(place->at, at);
    return true;
}

dtCrowdAgentParams params_of(const Crowd *c, const wgf_nav_priv_member_t *m)
{
    dtCrowdAgentParams p = {};
    p.radius = c->radius;
    p.height = c->height;
    p.maxSpeed = m->speed;
    p.maxAcceleration = m->speed * kQuick;
    p.collisionQueryRange = c->radius * 12.0f;
    p.pathOptimizationRange = c->radius * 30.0f;
    // one standing doesn't step aside: it is only pushed out of an agent it overlaps
    p.updateFlags = m->going ? (unsigned char)(DT_CROWD_ANTICIPATE_TURNS | DT_CROWD_OPTIMIZE_VIS |
                                               DT_CROWD_OPTIMIZE_TOPO | DT_CROWD_OBSTACLE_AVOIDANCE)
                             : (unsigned char)0;
    return p;
}

// The member's agent where its body is, joined to the crowd, or placed again, where it must be.
void sync(Crowd *c, wgf_nav_priv_member_t *m, float dt)
{
    const dtCrowdAgentParams params = params_of(c, m);
    wgf_nav_priv_place_t place;
    dtCrowdAgent *a;
    float velocity[3] = {0, 0, 0};
    bool joined = false;
    if (m->id >= 0) {
        a = c->crowd.getEditableAgent(m->id);
        a->corridor.movePosition(m->feet, query_of(c), filter_of(c));
        dtVcopy(a->npos, a->corridor.getPos());
        // carried somewhere its path doesn't lead by a straight walk: thrown over a wall, or put elsewhere
        if (across(a->npos, m->feet) > c->radius || fabsf(a->npos[1] - m->feet[1]) > c->height) {
            wgf_nav_priv_crowd_leave(c, m);
        }
    }
    if (m->id < 0) {
        if (!wgf_nav_priv_crowd_place(c, m->feet, false, &place)) {
            m->placed = false;
            return;
        }
        m->id = c->crowd.addAgent(place.at, &params);
        if (m->id < 0) {
            m->placed = false;
            return;
        }
        joined = true;
        m->asked = false;
    }
    a = c->crowd.getEditableAgent(m->id);
    if (a->state != DT_CROWDAGENT_STATE_WALKING) {
        wgf_nav_priv_crowd_leave(c, m);
        m->placed = false;
        return;
    }
    m->placed = true;
    c->crowd.updateAgentParameters(m->id, &params);
    if (!joined) {
        velocity[0] = (m->feet[0] - m->last[0]) / dt;
        velocity[2] = (m->feet[2] - m->last[2]) / dt;
    }
    dtVcopy(a->vel, velocity); // how it did move, a wall's stop and a knockback in it
    // one that isn't going anywhere of the crowd's is expected to go on as it is, or to stand
    if (!m->going) {
        if (m->steered) dtVset(a->dvel, 0, 0, 0);
        else dtVcopy(a->dvel, velocity);
    }
}

// The member's goal given to the crowd: a new path found, or the end of the one it has moved.
void ask(Crowd *c, wgf_nav_priv_member_t *m)
{
    dtCrowdAgent *a = c->crowd.getEditableAgent(m->id);
    const wgf_nav_priv_place_t *goal = &m->goal;
    if (!m->going) {
        if (a->targetState != DT_CROWDAGENT_TARGET_NONE) {
            float going_on[3];
            dtVcopy(going_on, a->dvel);
            c->crowd.resetMoveTarget(m->id);
            dtVcopy(a->dvel, going_on);
        }
        m->asked = false;
        return;
    }
    if (m->asked && a->targetState != DT_CROWDAGENT_TARGET_FAILED && a->targetState != DT_CROWDAGENT_TARGET_NONE &&
        across(goal->at, a->targetPos) <= kFollow * across(a->npos, goal->at)) {
        return;
    }
    if (m->asked && a->targetState != DT_CROWDAGENT_TARGET_FAILED && a->targetState != DT_CROWDAGENT_TARGET_NONE) {
        if (across(goal->at, m->planned) <= kReplan * across(a->npos, goal->at) + c->radius) {
            // its path is still being found, or doesn't reach it: there isn't an end to move yet
            if (a->targetState != DT_CROWDAGENT_TARGET_VALID || a->partial) return;
            if (a->corridor.moveTargetPosition(goal->at, query_of(c), filter_of(c)) &&
                across(a->corridor.getTarget(), goal->at) <= c->radius * 0.5f) {
                a->targetRef = a->corridor.getLastPoly();
                dtVcopy(a->targetPos, goal->at);
                return;
            }
        }
    }
    c->crowd.requestMoveTarget(m->id, goal->polygon, goal->at);
    dtVcopy(m->planned, goal->at);
    m->asked = true;
}

} // namespace

extern "C" void *wgf_nav_priv_crowd_make(void *detour, int capacity, float radius, float height)
{
    void *memory = dtAlloc(sizeof(Crowd), DT_ALLOC_PERM);
    dtObstacleAvoidanceParams avoidance;
    Crowd *c;
    if (memory == nullptr) return nullptr;
    c = new (memory) Crowd();
    c->capacity = capacity;
    c->radius = radius;
    c->height = height;
    if (!c->crowd.init(capacity, radius, (dtNavMesh *)wgf_nav_priv_detour_mesh(detour))) {
        wgf_nav_priv_crowd_free(c);
        return nullptr;
    }
    // 33 velocities tried for each agent where DetourCrowd's own tries 75
    avoidance = *c->crowd.getObstacleAvoidanceParams(0);
    avoidance.adaptiveDivs = 5;
    avoidance.adaptiveRings = 2;
    avoidance.adaptiveDepth = 3;
    c->crowd.setObstacleAvoidanceParams(0, &avoidance);
    return c;
}

extern "C" void wgf_nav_priv_crowd_free(void *crowd)
{
    Crowd *c = (Crowd *)crowd;
    if (c == nullptr) return;
    c->~Crowd();
    dtFree(c);
}

extern "C" int wgf_nav_priv_crowd_capacity(const void *crowd)
{
    return crowd != nullptr ? ((const Crowd *)crowd)->capacity : 0;
}

extern "C" void wgf_nav_priv_crowd_leave(void *crowd, wgf_nav_priv_member_t *member)
{
    if (crowd != nullptr && member->id >= 0) ((Crowd *)crowd)->crowd.removeAgent(member->id);
    member->id = -1;
    member->asked = false;
}

extern "C" bool wgf_nav_priv_crowd_place(void *crowd, const float point[3], bool far, wgf_nav_priv_place_t *place)
{
    Crowd *c = (Crowd *)crowd;
    const float reach[3] = {c->radius * 2.0f, c->height, c->radius * 2.0f};
    const float wide[3] = {reach[0] * 16.0f, reach[1] * 4.0f, reach[2] * 16.0f};
    return nearest(c, point, reach, place) || (far && nearest(c, point, wide, place));
}

extern "C" void wgf_nav_priv_crowd_along(void *crowd, const wgf_nav_priv_place_t *from, const float to[3],
                                         wgf_nav_priv_place_t *place)
{
    Crowd *c = (Crowd *)crowd;
    dtPolyRef visited[32];
    float at[3], height;
    int count = 0;
    *place = *from;
    if (dtStatusFailed(query_of(c)->moveAlongSurface(from->polygon, from->at, to, filter_of(c), at, visited, &count,
                                                     32)) ||
        count == 0) {
        return;
    }
    if (dtStatusSucceed(query_of(c)->getPolyHeight(visited[count - 1], at, &height))) at[1] = height;
    place->polygon = visited[count - 1];
    dtVcopy(place->at, at);
}

extern "C" void wgf_nav_priv_crowd_step(void *crowd, wgf_nav_priv_member_t **members, int count, float dt)
{
    Crowd *c = (Crowd *)crowd;
    int i;
    for (i = 0; i < count; i++) {
        sync(c, members[i], dt);
        if (members[i]->placed) ask(c, members[i]);
    }
    c->crowd.update(dt, nullptr);
    for (i = 0; i < count; i++) {
        wgf_nav_priv_member_t *m = members[i];
        float x = 0.0f, z = 0.0f, speed;
        if (m->placed) {
            const dtCrowdAgent *a = c->crowd.getAgent(m->id);
            x = (a->npos[0] - m->feet[0]) / dt;
            z = (a->npos[2] - m->feet[2]) / dt;
            speed = sqrtf(x * x + z * z);
            if (speed > m->speed) {
                x *= m->speed / speed;
                z *= m->speed / speed;
            } else if (!m->going && speed < kStill) {
                x = z = 0.0f;
            }
            if (!m->going && !m->steered) x = z = 0.0f; // nowhere it would go by itself
            if (!m->going || !m->patient || dtVlen(a->nvel) >= kCreep * m->speed) m->slow = 0.0f;
            else if ((m->slow += dt) > kPatience) x = z = 0.0f;
        }
        m->velocity[0] = x;
        m->velocity[1] = z;
        dtVcopy(m->last, m->feet);
    }
}
