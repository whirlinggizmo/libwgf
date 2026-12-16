// Recast's build of a navmesh (wgf_nav_priv.h): a level's triangles rasterized into cells, what an agent may
// stand in kept, its walls eroded by its radius, divided into regions (the watershed's, which make the best
// polygons for a navmesh built once), traced into polygons, and made into one tile of Detour's data. Reached
// only through the build's hook (wgf_nav_actor.c). Recast's recipe as its own sample's (RecastDemo's
// Sample_SoloMesh), with libwgf's agent.

#include <math.h>
#include <string.h>

#include "DetourNavMesh.h"
#include "DetourNavMeshBuilder.h"
#include "Recast.h"
#include "RecastAlloc.h"
#include "wgf_nav_build_priv.h"

namespace {

// What one build allocates, freed together however it ends.
struct Build {
    rcContext context{false};
    rcHeightfield *heightfield = nullptr;
    rcCompactHeightfield *compact = nullptr;
    rcContourSet *contours = nullptr;
    rcPolyMesh *polygons = nullptr;
    rcPolyMeshDetail *detail = nullptr;
    unsigned char *areas = nullptr;
    ~Build()
    {
        rcFreeHeightField(heightfield);
        rcFreeCompactHeightfield(compact);
        rcFreeContourSet(contours);
        rcFreePolyMesh(polygons);
        rcFreePolyMeshDetail(detail);
        rcFree(areas);
    }
};

} // namespace

extern "C" bool wgf_nav_priv_build(const float *points, int point_count, const int *indices, int triangle_count,
                                   const wgf_nav_priv_agent_t *agent, unsigned char **data, int *size)
{
    Build b;
    rcConfig c;
    *data = nullptr;
    *size = 0;
    memset(&c, 0, sizeof(c));
    // cells a third of the radius across, and half that high: Recast's advice for its agents
    c.cs = agent->radius / 3.0f;
    c.ch = c.cs / 2.0f;
    c.walkableSlopeAngle = agent->max_slope;
    c.walkableHeight = (int)ceilf(agent->height / c.ch);
    // rounded up: each top is rounded up to a whole cell as it is voxelized, so a step of the step
    // height is counted up to this many cells high, never more
    c.walkableClimb = (int)ceilf(agent->step_height / c.ch);
    c.walkableRadius = (int)ceilf(agent->radius / c.cs);
    c.maxEdgeLen = (int)(12.0f / c.cs);
    c.maxSimplificationError = 1.3f;
    // regions in metres, not cells, so a wide agent's coarser cells keep them: an island under 2 m
    // across is dropped, and regions under 6 m across are merged into their neighbours
    c.minRegionArea = (int)rcSqr(2.0f / c.cs);
    c.mergeRegionArea = (int)rcSqr(6.0f / c.cs);
    c.maxVertsPerPoly = DT_VERTS_PER_POLYGON;
    c.detailSampleDist = 6.0f * c.cs;
    c.detailSampleMaxError = c.ch;
    rcCalcBounds(points, point_count, c.bmin, c.bmax);
    rcCalcGridSize(c.bmin, c.bmax, c.cs, &c.width, &c.height);

    b.heightfield = rcAllocHeightfield();
    b.areas = (unsigned char *)rcAlloc((size_t)triangle_count, RC_ALLOC_TEMP);
    if (b.heightfield == nullptr || b.areas == nullptr ||
        !rcCreateHeightfield(&b.context, *b.heightfield, c.width, c.height, c.bmin, c.bmax, c.cs, c.ch)) {
        return false;
    }
    memset(b.areas, 0, (size_t)triangle_count);
    rcMarkWalkableTriangles(&b.context, c.walkableSlopeAngle, points, point_count, indices, triangle_count, b.areas);
    if (!rcRasterizeTriangles(&b.context, points, point_count, indices, b.areas, triangle_count, *b.heightfield,
                              c.walkableClimb)) {
        return false;
    }
    rcFilterLowHangingWalkableObstacles(&b.context, c.walkableClimb, *b.heightfield);
    rcFilterLedgeSpans(&b.context, c.walkableHeight, c.walkableClimb, *b.heightfield);
    rcFilterWalkableLowHeightSpans(&b.context, c.walkableHeight, *b.heightfield);

    b.compact = rcAllocCompactHeightfield();
    if (b.compact == nullptr ||
        !rcBuildCompactHeightfield(&b.context, c.walkableHeight, c.walkableClimb, *b.heightfield, *b.compact) ||
        !rcErodeWalkableArea(&b.context, c.walkableRadius, *b.compact) ||
        !rcBuildDistanceField(&b.context, *b.compact) ||
        !rcBuildRegions(&b.context, *b.compact, 0, c.minRegionArea, c.mergeRegionArea)) {
        return false;
    }
    b.contours = rcAllocContourSet();
    b.polygons = rcAllocPolyMesh();
    b.detail = rcAllocPolyMeshDetail();
    if (b.contours == nullptr || b.polygons == nullptr || b.detail == nullptr ||
        !rcBuildContours(&b.context, *b.compact, c.maxSimplificationError, c.maxEdgeLen, *b.contours) ||
        !rcBuildPolyMesh(&b.context, *b.contours, c.maxVertsPerPoly, *b.polygons) ||
        !rcBuildPolyMeshDetail(&b.context, *b.polygons, *b.compact, c.detailSampleDist, c.detailSampleMaxError,
                               *b.detail)) {
        return false;
    }
    if (b.polygons->npolys == 0) return false;
    for (int i = 0; i < b.polygons->npolys; i++) b.polygons->flags[i] = 1; // every polygon walkable

    dtNavMeshCreateParams p;
    memset(&p, 0, sizeof(p));
    p.verts = b.polygons->verts;
    p.vertCount = b.polygons->nverts;
    p.polys = b.polygons->polys;
    p.polyAreas = b.polygons->areas;
    p.polyFlags = b.polygons->flags;
    p.polyCount = b.polygons->npolys;
    p.nvp = b.polygons->nvp;
    p.detailMeshes = b.detail->meshes;
    p.detailVerts = b.detail->verts;
    p.detailVertsCount = b.detail->nverts;
    p.detailTris = b.detail->tris;
    p.detailTriCount = b.detail->ntris;
    p.walkableHeight = agent->height;
    p.walkableRadius = agent->radius;
    p.walkableClimb = agent->step_height;
    rcVcopy(p.bmin, b.polygons->bmin);
    rcVcopy(p.bmax, b.polygons->bmax);
    p.cs = c.cs;
    p.ch = c.ch;
    p.buildBvTree = true;
    return dtCreateNavMeshData(&p, data, size);
}
