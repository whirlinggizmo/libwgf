// DetourCrowd's agents (wgf_nav_crowd_priv.h). DetourCrowd moves its agents itself; here a body moves each
// one, so a step puts every agent where its body is, moves the crowd, and returns the way each was moved
// as a velocity for its body. DetourCrowd retains the agents and finds their paths; the rest of its update is
// this file's own (`move_all`), the same steps with less work in each: an agent chooses its way 30 times a
// second, not each step, from the others nearest it, which a grid of this file's finds.

#include <float.h>
#include <math.h>
#include <new>
#include <string.h>

#include "DetourAlloc.h"
#include "DetourCommon.h"
#include "DetourCrowd.h"
#include "DetourObstacleAvoidance.h"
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

const float kSight = 12.0f;   // how far an agent looks for the others and for walls, in radii
const float kCell = 3.0f;     // a cell of the grid the others are found in, in radii
const int kCrowd = 7;         // with this many others in its cell and those around it, an agent is in a crowd,
const float kCrowdSight = 4.0f; // where it looks this far for them: farther, it waits for those it could pass
const float kThink = 1.0f / 30.0f; // an agent chooses its way once in this many seconds, or each step if longer
const float kTopology = 0.5f; // the seconds between an agent's looks for a shorter path, one agent a step
const float kPartial = 1.0f;  // and between those for the rest of a path that doesn't reach its goal
const int kPushes = 4;        // the times those that overlap are pushed apart in a step
const float kPush = 0.7f;     // by this much of their overlap

const float kThere = 0.0005f;  // nearer than this, in units, a place is the same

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

// An agent in the grid: where it is, its cell, and its id.
struct Spot {
    float at[3];
    int column, row, id;
};

struct Crowd {
    dtCrowd crowd;
    dtObstacleAvoidanceQuery *avoid;
    dtObstacleAvoidanceParams avoidance;
    dtCrowdAgent *pool;    // every agent, by its id
    dtCrowdAgent **agents; // those stepped now
    Spot *spots, *loose;   // the grid: the agents by their cells' buckets, and room to sort them
    int *starts;           // where each bucket begins among them
    int buckets;           // a power of two
    int low[2], high[2];   // the cells there are agents in
    int steps;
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

dtCrowdAgentParams params_of(const Crowd *c, const wgf_nav_priv_member_t *m)
{
    dtCrowdAgentParams p = {};
    p.radius = c->radius;
    p.height = c->height;
    p.maxSpeed = m->speed;
    p.maxAcceleration = m->speed * kQuick;
    p.collisionQueryRange = kSight * c->radius;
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
    const dtCrowdAgentParams params = params_of(c, m);
    wgf_nav_priv_place_t place;
    dtCrowdAgent *a;
    float velocity[3] = {0, 0, 0};
    bool joined = false;
    if (m->id >= 0) {
        a = c->crowd.getEditableAgent(m->id);
        if (across(a->corridor.getPos(), m->feet) > kThere) {
            a->corridor.movePosition(m->feet, query_of(c), filter_of(c));
        }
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

int cell_of(const Crowd *c, float at)
{
    return (int)floorf(at / (kCell * c->radius));
}

int bucket_of(const Crowd *c, int column, int row)
{
    return (int)(((unsigned int)column * 0x8da6b343u + (unsigned int)row * 0xd8163841u) >> 7) & (c->buckets - 1);
}

// The agents into the grid, those of a bucket together.
void fill_grid(Crowd *c, int count)
{
    int i;
    memset(c->starts, 0, sizeof(int) * (size_t)(c->buckets + 1));
    for (i = 0; i < count; i++) {
        const dtCrowdAgent *a = c->agents[i];
        Spot *spot = &c->loose[i];
        dtVcopy(spot->at, a->npos);
        spot->column = cell_of(c, a->npos[0]);
        spot->row = cell_of(c, a->npos[2]);
        spot->id = (int)(a - c->pool);
        c->low[0] = i == 0 ? spot->column : dtMin(c->low[0], spot->column);
        c->low[1] = i == 0 ? spot->row : dtMin(c->low[1], spot->row);
        c->high[0] = i == 0 ? spot->column : dtMax(c->high[0], spot->column);
        c->high[1] = i == 0 ? spot->row : dtMax(c->high[1], spot->row);
        c->starts[bucket_of(c, spot->column, spot->row)]++;
    }
    for (i = 0; i < c->buckets; i++) c->starts[i + 1] += c->starts[i];
    for (i = count - 1; i >= 0; i--) { // each bucket from its end, back to its start
        c->spots[--c->starts[bucket_of(c, c->loose[i].column, c->loose[i].row)]] = c->loose[i];
    }
}

// One cell's agents within `sight` among `a`'s neighbours, which are the nearest, the nearest first. Returns
// how many others there are in the cell.
int meet_cell(const Crowd *c, dtCrowdAgent *a, int id, int column, int row, float sight)
{
    int here = 0;
    const int bucket = bucket_of(c, column, row);
    for (int i = c->starts[bucket]; i < c->starts[bucket + 1]; i++) {
        const Spot *spot = &c->spots[i];
        const float x = spot->at[0] - a->npos[0], z = spot->at[2] - a->npos[2], away = x * x + z * z;
        int k;
        if (spot->column != column || spot->row != row || spot->id == id) continue;
        here++;
        if (away > sight * sight || fabsf(spot->at[1] - a->npos[1]) >= c->height) continue;
        if (a->nneis == DT_CROWDAGENT_MAX_NEIGHBOURS) {
            if (away >= a->neis[a->nneis - 1].dist) continue;
            a->nneis--;
        }
        for (k = a->nneis++; k > 0 && a->neis[k - 1].dist > away; k--) a->neis[k] = a->neis[k - 1];
        a->neis[k].idx = spot->id;
        a->neis[k].dist = away;
    }
    return here;
}

// The others nearest `a`, looked for cell by cell outward until none farther out is nearer.
void meet(const Crowd *c, dtCrowdAgent *a)
{
    const float size = kCell * c->radius;
    float sight = kSight * c->radius;
    int around = 0;
    const int column = cell_of(c, a->npos[0]), row = cell_of(c, a->npos[2]), id = (int)(a - c->pool);
    const float x = a->npos[0] - (float)column * size, z = a->npos[2] - (float)row * size;
    const float inside = dtMin(dtMin(x, size - x), dtMin(z, size - z)); // to the nearest side of its own cell
    const int most = (int)ceilf(kSight / kCell);
    a->nneis = 0;
    for (int out = 0; out <= most; out++) {
        const int first = dtMax(row - out, c->low[1]), last = dtMin(row + out, c->high[1]);
        for (int r = first; r <= last; r++) {
            const bool edge = r == row - out || r == row + out;
            for (int k = column - out; k <= column + out; k += edge || out == 0 ? 1 : 2 * out) {
                if (k >= c->low[0] && k <= c->high[0]) around += meet_cell(c, a, id, k, r, sight);
            }
        }
        if (out == 1 && around >= kCrowd) {
            sight = kCrowdSight * c->radius;
            while (a->nneis > 0 && a->neis[a->nneis - 1].dist > sight * sight) a->nneis--;
        }
        const float seen = (float)out * size + inside;
        if (seen >= sight) break;
        if (a->nneis == DT_CROWDAGENT_MAX_NEIGHBOURS && a->neis[a->nneis - 1].dist <= seen * seen) break;
    }
}

// The paths asked for, found by DetourCrowd's update. The agents are on a link between two parts of the
// navmesh as far as it knows, where it doesn't do anything else with them.
void find_paths(Crowd *c, int count, float dt)
{
    dtCrowdAgent *longest = nullptr;
    bool asked = false;
    int i;
    for (i = 0; i < count; i++) {
        dtCrowdAgent *a = c->agents[i];
        if (a->targetState == DT_CROWDAGENT_TARGET_NONE) continue;
        a->targetReplanTime += dt;
        if (a->targetState == DT_CROWDAGENT_TARGET_VALID && a->targetReplanTime > kPartial &&
            a->corridor.getPathCount() < 10 && a->corridor.getLastPoly() != a->targetRef) {
            a->targetPathqRef = DT_PATHQ_INVALID;
            a->targetReplan = true;
            a->targetState = DT_CROWDAGENT_TARGET_REQUESTING;
        }
        if (a->targetState != DT_CROWDAGENT_TARGET_VALID && a->targetState != DT_CROWDAGENT_TARGET_FAILED) asked = true;
        if ((a->params.updateFlags & DT_CROWD_OPTIMIZE_TOPO) == 0) continue;
        a->topologyOptTime += dt;
        if (a->topologyOptTime >= kTopology && (longest == nullptr || a->topologyOptTime > longest->topologyOptTime)) {
            longest = a;
        }
    }
    if (asked) {
        for (i = 0; i < count; i++) c->agents[i]->state = DT_CROWDAGENT_STATE_OFFMESH;
        c->crowd.update(dt, nullptr);
        for (i = 0; i < count; i++) c->agents[i]->state = DT_CROWDAGENT_STATE_WALKING;
    }
    if (longest != nullptr) {
        longest->corridor.optimizePathTopology(query_of(c), filter_of(c));
        longest->topologyOptTime = 0.0f;
    }
}

// The velocity `a` would have by itself: toward its path's next corner, turning ahead of it toward the one
// after, and slowing over the last two radii.
void steer(Crowd *c, dtCrowdAgent *a)
{
    dtNavMeshQuery *query = query_of(c);
    const float slowing = 2.0f * c->radius;
    float way[3] = {0, 0, 0}, speed = 1.0f;
    a->ncorners = a->corridor.findCorners(a->cornerVerts, a->cornerFlags, a->cornerPolys, DT_CROWDAGENT_MAX_CORNERS,
                                          query, filter_of(c));
    if (a->ncorners > 0) {
        const float *corner = a->cornerVerts, *after = &a->cornerVerts[dtMin(1, a->ncorners - 1) * 3];
        const float *last = &a->cornerVerts[(a->ncorners - 1) * 3];
        float next[3];
        a->corridor.optimizePathVisibility(after, a->params.pathOptimizationRange, query, filter_of(c));
        dtVsub(way, corner, a->npos);
        dtVsub(next, after, a->npos);
        way[1] = next[1] = 0.0f;
        const float near = dtVlen(way), far = dtVlen(next);
        if (far > 0.001f) dtVmad(way, way, next, -0.5f * near / far);
        const float length = dtVlen(way);
        if (length > 0.0f) dtVscale(way, way, 1.0f / length);
        if ((a->cornerFlags[a->ncorners - 1] & DT_STRAIGHTPATH_END) != 0) {
            speed = dtMin(across(a->npos, last) / slowing, 1.0f);
        }
    }
    a->desiredSpeed = a->params.maxSpeed;
    dtVscale(a->dvel, way, a->desiredSpeed * speed);
}

// The velocity nearest that which doesn't lead into the others or a wall.
void avoid(Crowd *c, dtCrowdAgent *a)
{
    c->avoid->reset();
    for (int k = 0; k < a->nneis; k++) {
        const dtCrowdAgent *other = &c->pool[a->neis[k].idx];
        c->avoid->addCircle(other->npos, other->params.radius, other->vel, other->dvel);
    }
    for (int k = 0; k < a->boundary.getSegmentCount(); k++) {
        const float *s = a->boundary.getSegment(k);
        if (dtTriArea2D(a->npos, s, s + 3) >= 0.0f) c->avoid->addSegment(s, s + 3);
    }
    c->avoid->sampleVelocityAdaptive(a->npos, c->radius, a->desiredSpeed, a->vel, a->dvel, a->nvel, &c->avoidance);
}

// Those that overlap pushed out of each other, half the way each, a few times over.
void push_apart(Crowd *c, int count)
{
    const float touching = 2.0f * c->radius, near = 1.25f * touching;
    int i, k, times, packed = 0;
    for (i = 0; i < count; i++) { // those with another near enough to overlap, first
        dtCrowdAgent *a = c->agents[i];
        for (k = 0; k < a->nneis; k++) {
            const dtCrowdAgent *other = &c->pool[a->neis[k].idx];
            const float x = other->npos[0] - a->npos[0], z = other->npos[2] - a->npos[2];
            if (other->active && x * x + z * z < near * near) break;
        }
        if (k == a->nneis) continue;
        c->agents[i] = c->agents[packed];
        c->agents[packed++] = a;
    }
    for (times = 0; times < kPushes; times++) {
        for (i = 0; i < packed; i++) {
            dtCrowdAgent *a = c->agents[i];
            int met = 0;
            dtVset(a->disp, 0, 0, 0);
            for (k = 0; k < a->nneis; k++) {
                const dtCrowdAgent *other = &c->pool[a->neis[k].idx];
                float x = a->npos[0] - other->npos[0], z = a->npos[2] - other->npos[2], push;
                const float away2 = x * x + z * z;
                if (!other->active || away2 > touching * touching || fabsf(a->npos[1] - other->npos[1]) >= c->height) {
                    continue;
                }
                const float away = sqrtf(away2);
                if (away < 0.0001f) { // one on the other: each its own way across
                    const float side = a > other ? 1.0f : -1.0f;
                    x = -side * a->dvel[2];
                    z = side * a->dvel[0];
                    push = 0.01f;
                } else {
                    push = (touching - away) / away * 0.5f * kPush;
                }
                a->disp[0] += x * push;
                a->disp[2] += z * push;
                met++;
            }
            if (met > 1) dtVscale(a->disp, a->disp, 1.0f / (float)met);
        }
        for (i = 0; i < packed; i++) dtVadd(c->agents[i]->npos, c->agents[i]->npos, c->agents[i]->disp);
    }
}

// Every agent on the navmesh moved by `dt` seconds, as dtCrowd::update does.
void move_all(Crowd *c, wgf_nav_priv_member_t **members, int count, float dt)
{
    const int every = (int)dtClamp(kThink / dt + 0.5f, 1.0f, 8.0f);
    int i, n = 0;
    for (i = 0; i < count; i++) {
        if (members[i]->placed) c->agents[n++] = c->crowd.getEditableAgent(members[i]->id);
    }
    c->steps++;
    find_paths(c, n, dt);
    fill_grid(c, n);
    for (int pass = 0; pass < 2; pass++) { // which way each would go, and then around the others
        for (i = 0; i < n; i++) {
            dtCrowdAgent *a = c->agents[i];
            const bool walks = a->targetState != DT_CROWDAGENT_TARGET_NONE;
            if (!walks && pass == 1) dtVcopy(a->nvel, a->dvel);
            if ((c->steps + (int)(a - c->pool)) % every != 0) continue;
            if (pass == 0) meet(c, a);
            if (!walks) continue;
            if (pass == 1) {
                avoid(c, a);
                continue;
            }
            if (across(a->npos, a->boundary.getCenter()) > 0.25f * a->params.collisionQueryRange) {
                a->boundary.update(a->corridor.getFirstPoly(), a->npos, a->params.collisionQueryRange, query_of(c),
                                   filter_of(c));
            }
            steer(c, a);
        }
    }
    for (i = 0; i < n; i++) { // toward it, as fast as it speeds up
        dtCrowdAgent *a = c->agents[i];
        const float most = a->params.maxAcceleration * dt;
        float more[3];
        dtVsub(more, a->nvel, a->vel);
        const float length = dtVlen(more);
        dtVmad(a->vel, a->vel, more, length > most ? most / length : 1.0f);
        if (dtVlen(a->vel) > 0.0001f) dtVmad(a->npos, a->npos, a->vel, dt);
        else dtVset(a->vel, 0, 0, 0);
    }
    push_apart(c, n);
    for (i = 0; i < n; i++) { // and no farther than the navmesh goes
        dtCrowdAgent *a = c->agents[i];
        if (across(a->npos, a->corridor.getPos()) > kThere) {
            a->corridor.movePosition(a->npos, query_of(c), filter_of(c));
        }
        dtVcopy(a->npos, a->corridor.getPos());
        if (a->targetState == DT_CROWDAGENT_TARGET_NONE) {
            a->corridor.reset(a->corridor.getFirstPoly(), a->npos);
            a->partial = false;
        }
    }
}

template <typename T> bool room(T **out, int count)
{
    *out = (T *)dtAlloc(sizeof(T) * (size_t)count, DT_ALLOC_PERM);
    return *out != nullptr;
}

} // namespace

extern "C" void *wgf_nav_priv_crowd_make(void *detour, int capacity, float radius, float height)
{
    void *memory = dtAlloc(sizeof(Crowd), DT_ALLOC_PERM);
    Crowd *c;
    if (memory == nullptr) return nullptr;
    c = new (memory) Crowd();
    c->capacity = capacity;
    c->radius = radius;
    c->height = height;
    c->mesh = (dtNavMesh *)wgf_nav_priv_detour_mesh(detour);
    c->search = (dtNavMeshQuery *)wgf_nav_priv_detour_query(detour);
    c->polygons = tile_of(c)->header != nullptr ? tile_of(c)->header->polyCount : 0;
    c->buckets = 64;
    while (c->buckets < 2 * capacity) c->buckets *= 2;
    c->avoid = dtAllocObstacleAvoidanceQuery();
    if (c->avoid == nullptr || !c->avoid->init(DT_CROWDAGENT_MAX_NEIGHBOURS, 8) || !room(&c->agents, capacity) ||
        !room(&c->spots, capacity) || !room(&c->loose, capacity) || !room(&c->starts, c->buckets + 1) ||
        !room(&c->load, c->polygons + 1) || !room(&c->extent, c->polygons + 1) ||
        !c->crowd.init(capacity, radius, c->mesh)) {
        wgf_nav_priv_crowd_free(c);
        return nullptr;
    }
    c->pool = c->crowd.getEditableAgent(0);
    // 33 velocities tried for each agent where DetourCrowd's own tries 75
    c->avoidance = *c->crowd.getObstacleAvoidanceParams(0);
    c->avoidance.adaptiveDivs = 5;
    c->avoidance.adaptiveRings = 2;
    c->avoidance.adaptiveDepth = 3;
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
    dtFreeObstacleAvoidanceQuery(c->avoid);
    dtFree(c->agents);
    dtFree(c->spots);
    dtFree(c->loose);
    dtFree(c->starts);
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
    move_all(c, members, count, dt);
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
