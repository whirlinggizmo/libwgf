// DetourCrowd's agents (wgf_nav_crowd_priv.h). DetourCrowd moves its agents itself; here a body moves each
// one, so a step puts every agent where its body is, updates the crowd, and returns the way each was moved
// as a velocity for its body.

#include <float.h>
#include <math.h>
#include <new>
#include <string.h>

#include "DetourAlloc.h"
#include "DetourCommon.h"
#include "DetourCrowd.h"
#include "DetourProximityGrid.h"
#include "wgf_nav_build_priv.h"
#include "wgf_nav_crowd_priv.h"

namespace {

const float kQuick = 8.0f;    // an agent comes up to its speed in 1 / this seconds
const float kFollow = 0.05f;  // a goal moved this much of the way there: the path's end moved with it
const float kReplan = 0.25f;  // a goal moved this much of the way there: the path found again
const float kCreep = 0.15f;   // a patient agent left less than this of its speed by the others stands
const float kPatience = 0.25f; // once it has been for this many seconds: it comes up to its speed from slower
const float kEase = 0.04f;    // a velocity follows the crowd's over about this many seconds
const float kStill = 0.02f;   // a standing agent pushed slower than this, in units a second, stands

// How far an agent looks for the others, in radii. DetourCrowd takes the first kSeen its grid has within that, not
// the nearest, so in a crowd it looks less far: with more there, it would miss those it stands in.
const float kSight = 12.0f;
const float kNearSight = 3.0f; // and at the least
const float kCloser = 0.7f;    // looked this much less far where there are kSeen, and farther again
const int kSeen = 32;          // where there are fewer than kFew
const int kFew = 12;

// Crowded ground (wgf_navmesh_set_crowding). A member held up counts on the polygon at the narrowest gap of its
// path just ahead, since a queue stands on the open floor before what it waits for. Detour charges a
// polygon by its area, one of 64: they are levels of cost here, each kStep dearer than the last.
const int kLevels = 63;
const float kStep = 1.15f;
const float kSlow = 0.25f;     // going at under this of its speed, a member is held up
const float kStuck = 0.5f;     // once it has for this many seconds
const float kAhead = 10.0f;    // it counts on a gap within this of it, in units along its path
const float kLongest = 30.0f;  // it counts once more for each second it has been, up to this many
const float kFade = 1.0f;      // the seconds a count comes and goes over
const float kLook = 1.0f;      // the seconds between its looks for another way
const float kWatch = 0.25f;    // and between those for its target
const float kShorter = 0.67f;  // the part of its way's length another must be to be taken
const int kLooks = 4;          // the members that look in a step
const int kPath = 256;         // a path's polygons at most

struct Crowd {
    dtCrowd crowd;
    dtNavMesh *mesh;
    dtNavMeshQuery *search; // the navmesh's own, for whole paths
    int capacity;
    float radius, height;
    int polygons;  // the first tile's: the one there is
    float *load;   // the members held up, by polygon, and so counted now
    float *extent; // and about how far it is through each
    int turn;      // the member that looks next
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

// How far the member looks for the others now, from where they were at the last step.
float sight_of(const Crowd *c, const wgf_nav_priv_member_t *m)
{
    const float most = kSight * c->radius, least = kNearSight * c->radius;
    const float before = m->sight > 0.0f ? m->sight : most;
    float range = before;
    unsigned short seen[kSeen];
    const dtProximityGrid *grid = c->crowd.getGrid();
    for (;;) {
        const int n = grid->queryItems(m->feet[0] - range, m->feet[2] - range, m->feet[0] + range, m->feet[2] + range,
                                       seen, kSeen);
        if (n < kFew && range == before) return dtMin(range / kCloser, most);
        if (n < kSeen || range <= least) return range;
        range = dtMax(range * kCloser, least);
    }
}

dtCrowdAgentParams params_of(const Crowd *c, const wgf_nav_priv_member_t *m)
{
    dtCrowdAgentParams p = {};
    p.radius = c->radius;
    p.height = c->height;
    p.maxSpeed = m->speed;
    p.maxAcceleration = m->speed * kQuick;
    p.collisionQueryRange = m->sight;
    p.pathOptimizationRange = c->radius * 30.0f;
    // one standing doesn't step aside: it is only pushed out of an agent it overlaps
    // one that took another way isn't led back to the first
    p.updateFlags = m->going ? (unsigned char)(DT_CROWD_ANTICIPATE_TURNS | DT_CROWD_OPTIMIZE_VIS |
                                               (m->turned ? 0 : DT_CROWD_OPTIMIZE_TOPO) | DT_CROWD_OBSTACLE_AVOIDANCE)
                             : (unsigned char)0;
    return p;
}

// The member's agent where its body is, joined to the crowd, or placed again, where it must be.
void sync(Crowd *c, wgf_nav_priv_member_t *m, float dt)
{
    m->sight = sight_of(c, m);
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

const dtMeshTile *tile_of(const Crowd *c)
{
    return const_cast<const dtNavMesh *>(c->mesh)->getTile(0);
}

int index_of(const Crowd *c, dtPolyRef polygon)
{
    const int i = (int)c->mesh->decodePolyIdPoly(polygon);
    return i < c->polygons ? i : -1;
}

// The edge from polygon `a` into `b`: its middle, and its width; false where they don't share one.
bool gap(const Crowd *c, dtPolyRef a, dtPolyRef b, float middle[3], float *width)
{
    const dtMeshTile *tile = tile_of(c);
    const int from = index_of(c, a);
    if (from < 0) return false;
    const dtPoly *poly = &tile->polys[from];
    for (unsigned int l = poly->firstLink; l != DT_NULL_LINK; l = tile->links[l].next) {
        if (tile->links[l].ref != b) continue;
        const float *p = &tile->verts[poly->verts[tile->links[l].edge] * 3];
        const float *q = &tile->verts[poly->verts[(tile->links[l].edge + 1) % poly->vertCount] * 3];
        dtVlerp(middle, p, q, 0.5f);
        *width = dtVdist(p, q);
        return true;
    }
    return false;
}

float charge(const Crowd *c, dtPolyRef polygon)
{
    unsigned char area = 0;
    c->mesh->getPolyArea(polygon, &area);
    return c->crowd.getFilter(0)->getAreaCost(area);
}

// How long a path is, through the middles of its gaps, its crowded ground charged.
float length_of(const Crowd *c, const float from[3], const float to[3], const dtPolyRef *path, int count)
{
    float at[3], next[3], width, length = 0.0f;
    dtVcopy(at, from);
    for (int i = 0; i + 1 < count; i++) {
        if (!gap(c, path[i], path[i + 1], next, &width)) return FLT_MAX;
        length += dtVdist(at, next) * charge(c, path[i]);
        dtVcopy(at, next);
    }
    return length + dtVdist(at, to) * (count > 0 ? charge(c, path[count - 1]) : 1.0f);
}

// The members held up counted, and the polygons charged for them.
void count_held(Crowd *c, wgf_nav_priv_member_t **members, int count, float crowding, float dt)
{
    const float fade = dtMin(dt / kFade, 1.0f);
    const dtPolyRef base = c->mesh->getPolyRefBase(tile_of(c));
    int i, k;
    for (i = 0; i < c->polygons; i++) c->load[i] -= c->load[i] * fade;
    for (i = 0; i < count; i++) {
        const wgf_nav_priv_member_t *m = members[i];
        const dtCrowdAgent *a;
        float at[3], next[3], width, narrowest = FLT_MAX, along = 0.0f;
        int narrow = -1;
        if (!m->placed || m->stuck < kStuck) continue;
        a = c->crowd.getAgent(m->id);
        dtVcopy(at, a->npos);
        for (k = 0; k + 1 < a->corridor.getPathCount() && along < kAhead; k++) {
            if (!gap(c, a->corridor.getPath()[k], a->corridor.getPath()[k + 1], next, &width)) break;
            along += dtVdist(at, next);
            dtVcopy(at, next);
            if (along < kAhead && width < narrowest - 0.01f) {
                narrowest = width;
                narrow = index_of(c, a->corridor.getPath()[k + 1]); // the tighter side of it: a stair, not its foot
                const int before = index_of(c, a->corridor.getPath()[k]);
                if (before >= 0 && (narrow < 0 || c->extent[before] < c->extent[narrow])) narrow = before;
            }
        }
        if (narrow >= 0) c->load[narrow] += fade * (1.0f + dtMin(m->stuck, kLongest));
    }
    for (i = 0; i < c->polygons; i++) {
        const float cost = 1.0f + c->load[i] * crowding / c->extent[i];
        const int level = c->load[i] < 0.05f ? 0 : (int)(logf(cost) / logf(kStep) + 0.5f);
        c->mesh->setPolyArea(base | (dtPolyRef)i, (unsigned char)dtMin(level, kLevels));
    }
}

// Whether a member's target is a straight walk away, on its own floor.
bool sees(Crowd *c, const wgf_nav_priv_member_t *m)
{
    const dtCrowdAgent *a = c->crowd.getAgent(m->id);
    float hit = 0.0f, normal[3];
    dtPolyRef path[64];
    int count = 0;
    return m->target.polygon != 0 && fabsf(m->target.at[1] - a->npos[1]) < 2.0f * c->radius &&
           !dtStatusFailed(c->search->raycast(a->corridor.getFirstPoly(), a->npos, m->target.at, filter_of(c), &hit,
                                              normal, path, &count, 64)) &&
           hit == FLT_MAX;
}

// A member held up looks for another way to its target, and takes one that is shorter by enough.
void look(Crowd *c, wgf_nav_priv_member_t *m)
{
    dtCrowdAgent *a = c->crowd.getEditableAgent(m->id);
    dtPolyRef path[kPath];
    int count = 0;
    if (a->targetState != DT_CROWDAGENT_TARGET_VALID || a->partial || m->target.polygon == 0) return;
    const int own = a->corridor.getPathCount();
    const float *goal = a->corridor.getTarget();
    const float now = length_of(c, a->npos, goal, a->corridor.getPath(), own) +
                      dtVdist(goal, m->target.at) * charge(c, a->corridor.getLastPoly());
    if (dtStatusFailed(c->search->findPath(a->corridor.getFirstPoly(), m->target.polygon, a->npos, m->target.at,
                                           filter_of(c), path, &count, kPath)) ||
        count == 0 || path[count - 1] != m->target.polygon ||
        length_of(c, a->npos, m->target.at, path, count) > kShorter * now) {
        return;
    }
    a->corridor.setCorridor(m->target.at, path, count);
    a->boundary.reset();
    a->targetRef = m->target.polygon;
    dtVcopy(a->targetPos, m->target.at);
    dtVcopy(m->planned, m->target.at);
    m->goal = m->target;
    m->turned = true;
    m->stuck = 0.0f;
}

// The goal of a member that took another way has moved: its way led on from its end to there, unless
// that is longer by enough than the way there now. False where there isn't one.
bool lead_on(Crowd *c, wgf_nav_priv_member_t *m)
{
    dtCrowdAgent *a = c->crowd.getEditableAgent(m->id);
    const float *goal = m->goal.at;
    dtPolyRef path[kPath], on[kPath];
    int count = 0, more = 0;
    if (a->targetState != DT_CROWDAGENT_TARGET_VALID || a->partial) return false;
    const int own = a->corridor.getPathCount();
    if (dtStatusFailed(c->search->findPath(a->corridor.getLastPoly(), m->goal.polygon, a->corridor.getTarget(), goal,
                                           filter_of(c), on, &more, kPath)) ||
        more == 0 || on[more - 1] != m->goal.polygon || own + more - 1 > kPath) {
        return false;
    }
    memcpy(path, a->corridor.getPath(), sizeof(dtPolyRef) * (size_t)own);
    memcpy(path + own, on + 1, sizeof(dtPolyRef) * (size_t)(more - 1));
    count = own + more - 1;
    for (int i = 0; i < count; i++) { // where it comes back on itself, straight on
        for (int k = count - 1; k > i; k--) {
            if (path[k] != path[i]) continue;
            memmove(path + i, path + k, sizeof(dtPolyRef) * (size_t)(count - k));
            count -= k - i;
            break;
        }
    }
    if (dtStatusFailed(c->search->findPath(path[0], m->goal.polygon, a->npos, goal, filter_of(c), on, &more, kPath)) ||
        more == 0) {
        return false;
    }
    if (length_of(c, a->npos, goal, on, more) < kShorter * length_of(c, a->npos, goal, path, count)) return false;
    a->corridor.setCorridor(goal, path, count);
    a->boundary.reset();
    a->targetRef = m->goal.polygon;
    dtVcopy(a->targetPos, goal);
    return true;
}

// The members held up at a crowded place spread over the other ways to where they are going.
void spread(Crowd *c, wgf_nav_priv_member_t **members, int count, float crowding, float dt)
{
    int i, looks = 0;
    for (i = 0; i < count; i++) {
        wgf_nav_priv_member_t *m = members[i];
        m->watched += dt;
        if (m->placed && m->going && m->watched >= kWatch) {
            m->watched = 0.0f;
            m->sees = sees(c, m);
        }
        const bool slow = m->placed && m->going && m->steered && !m->sees &&
                          dtVlen(c->crowd.getAgent(m->id)->vel) < kSlow * m->speed;
        m->stuck = slow ? m->stuck + dt : 0.0f;
        m->looked += dt;
    }
    count_held(c, members, count, crowding, dt);
    for (i = 0; crowding > 0.0f && i < count && looks < kLooks; i++) { // a few of them look, in turn
        wgf_nav_priv_member_t *m = members[(c->turn + i) % count];
        if (m->stuck < kStuck || m->looked < kLook) continue;
        m->looked = 0.0f;
        looks++;
        look(c, m);
    }
    c->turn = count > 0 ? (c->turn + i) % count : 0;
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
        m->asked = m->turned = false;
        return;
    }
    if (m->asked && a->targetState != DT_CROWDAGENT_TARGET_FAILED && a->targetState != DT_CROWDAGENT_TARGET_NONE &&
        across(goal->at, a->targetPos) <= kFollow * across(a->npos, goal->at)) {
        return;
    }
    if (m->asked && a->targetState != DT_CROWDAGENT_TARGET_FAILED && a->targetState != DT_CROWDAGENT_TARGET_NONE) {
        if (m->turned || across(goal->at, m->planned) <= kReplan * across(a->npos, goal->at) + c->radius) {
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
    if (m->asked && m->turned && lead_on(c, m)) return;
    m->turned = false;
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
    c->mesh = (dtNavMesh *)wgf_nav_priv_detour_mesh(detour);
    c->search = (dtNavMeshQuery *)wgf_nav_priv_detour_query(detour);
    c->polygons = tile_of(c)->header != nullptr ? tile_of(c)->header->polyCount : 0;
    c->load = (float *)dtAlloc(sizeof(float) * (size_t)(c->polygons + 1), DT_ALLOC_PERM);
    c->extent = (float *)dtAlloc(sizeof(float) * (size_t)(c->polygons + 1), DT_ALLOC_PERM);
    if (c->load == nullptr || c->extent == nullptr || !c->crowd.init(capacity, radius, c->mesh)) {
        wgf_nav_priv_crowd_free(c);
        return nullptr;
    }
    // 33 velocities tried for each agent where DetourCrowd's own tries 75
    avoidance = *c->crowd.getObstacleAvoidanceParams(0);
    avoidance.adaptiveDivs = 5;
    avoidance.adaptiveRings = 2;
    avoidance.adaptiveDepth = 3;
    c->crowd.setObstacleAvoidanceParams(0, &avoidance);
    for (int i = 0; i <= kLevels; i++) c->crowd.getEditableFilter(0)->setAreaCost(i, powf(kStep, (float)i));
    for (int i = 0; i < c->polygons; i++) {
        const dtMeshTile *tile = tile_of(c);
        const dtPoly *poly = &tile->polys[i];
        float area = 0.0f;
        for (int k = 2; k < poly->vertCount; k++) {
            area += dtTriArea2D(&tile->verts[poly->verts[0] * 3], &tile->verts[poly->verts[k - 1] * 3],
                                &tile->verts[poly->verts[k] * 3]);
        }
        c->load[i] = 0.0f;
        c->extent[i] = dtMax(sqrtf(fabsf(area) * 0.5f), 0.3f);
        c->mesh->setPolyArea(c->mesh->getPolyRefBase(tile) | (dtPolyRef)i, 0);
    }
    return c;
}

extern "C" void wgf_nav_priv_crowd_free(void *crowd)
{
    Crowd *c = (Crowd *)crowd;
    if (c == nullptr) return;
    dtFree(c->load);
    dtFree(c->extent);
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
    member->turned = false;
    member->stuck = member->looked = 0.0f;
    member->sees = false;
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

extern "C" void wgf_nav_priv_crowd_step(void *crowd, wgf_nav_priv_member_t **members, int count, float crowding,
                                        float dt)
{
    Crowd *c = (Crowd *)crowd;
    const float ease = 1.0f - expf(-dt / kEase);
    int i;
    for (i = 0; i < count; i++) {
        sync(c, members[i], dt);
        if (members[i]->placed) ask(c, members[i]);
    }
    spread(c, members, count, crowding, dt);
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
        if (m->placed && m->steered) { // eased: those pushed from one side and then the other don't turn each step
            x = m->velocity[0] + (x - m->velocity[0]) * ease;
            z = m->velocity[1] + (z - m->velocity[1]) * ease;
            if (x * x + z * z < kStill * kStill) x = z = 0.0f;
        }
        m->velocity[0] = x;
        m->velocity[1] = z;
        dtVcopy(m->last, m->feet);
    }
}
