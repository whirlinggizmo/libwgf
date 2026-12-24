// Detour's navmesh and its queries (wgf_nav_priv.h). The navmesh is tiled from the start, though one tile is
// built now, so a level loaded in pieces adds its tiles to it later.

#include <new>
#include <string.h>

#include "DetourAlloc.h"
#include "DetourCommon.h"
#include "DetourNavMesh.h"
#include "DetourNavMeshQuery.h"
#include "wgf_nav_build_priv.h"

namespace {

const int kTiles = 256;    // 8 bits of a polygon's reference, the rest its polygon's
const int kSearch = 2048;  // the nodes a search visits at most
const int kPolygons = 256; // a path's polygons at most

struct Detour {
    dtNavMesh *mesh;
    dtNavMeshQuery *query;
    dtQueryFilter filter;
};

} // namespace

extern "C" void *wgf_nav_priv_detour_make(unsigned char *data, int size)
{
    const dtMeshHeader *header = (const dtMeshHeader *)data;
    dtNavMeshParams params;
    Detour *d = (Detour *)dtAlloc(sizeof(Detour), DT_ALLOC_PERM);
    if (d == nullptr) {
        dtFree(data);
        return nullptr;
    }
    new (d) Detour();
    d->mesh = dtAllocNavMesh();
    d->query = dtAllocNavMeshQuery();
    memset(&params, 0, sizeof(params));
    dtVcopy(params.orig, header->bmin);
    params.tileWidth = header->bmax[0] - header->bmin[0];
    params.tileHeight = header->bmax[2] - header->bmin[2];
    params.maxTiles = kTiles;
    params.maxPolys = 1 << (22 - 8);
    if (d->mesh == nullptr || d->query == nullptr || dtStatusFailed(d->mesh->init(&params)) ||
        dtStatusFailed(d->mesh->addTile(data, size, DT_TILE_FREE_DATA, 0, nullptr))) {
        dtFree(data); // a tile added is freed with the navmesh; one refused, here
        wgf_nav_priv_detour_free(d);
        return nullptr;
    }
    if (dtStatusFailed(d->query->init(d->mesh, kSearch))) {
        wgf_nav_priv_detour_free(d);
        return nullptr;
    }
    return d;
}

extern "C" void wgf_nav_priv_detour_free(void *detour)
{
    Detour *d = (Detour *)detour;
    if (d == nullptr) return;
    dtFreeNavMeshQuery(d->query);
    dtFreeNavMesh(d->mesh);
    d->~Detour();
    dtFree(d);
}

extern "C" void *wgf_nav_priv_detour_mesh(void *detour)
{
    return ((Detour *)detour)->mesh;
}

extern "C" void *wgf_nav_priv_detour_query(void *detour)
{
    return ((Detour *)detour)->query;
}

extern "C" int wgf_nav_priv_detour_path(void *detour, const float from[3], const float to[3], const float reach[3],
                                        float *points, int max)
{
    Detour *d = (Detour *)detour;
    dtPolyRef start = 0, end = 0, path[kPolygons];
    float start_at[3], end_at[3], wide[3] = {reach[0] * 16.0f, reach[1] * 4.0f, reach[2] * 16.0f};
    int polygons = 0, corners = 0;
    if (d == nullptr || max < 1) return 0;
    if (dtStatusFailed(d->query->findNearestPoly(from, reach, &d->filter, &start, start_at)) || start == 0) return 0;
    // an end off the navmesh moves to the nearest place on it, further afield than the start would
    if ((dtStatusFailed(d->query->findNearestPoly(to, reach, &d->filter, &end, end_at)) || end == 0) &&
        (dtStatusFailed(d->query->findNearestPoly(to, wide, &d->filter, &end, end_at)) || end == 0)) {
        dtVcopy(points, start_at);
        return 1;
    }
    // an end that can't be reached: the path ends at the polygon nearest it, at the place nearest it there
    if (dtStatusFailed(d->query->findPath(start, end, start_at, end_at, &d->filter, path, &polygons, kPolygons)) ||
        polygons == 0) {
        dtVcopy(points, start_at);
        return 1;
    }
    if (path[polygons - 1] != end) d->query->closestPointOnPoly(path[polygons - 1], end_at, end_at, nullptr);
    if (dtStatusFailed(d->query->findStraightPath(start_at, end_at, path, polygons, points, nullptr, nullptr, &corners,
                                                  max))) {
        dtVcopy(points, start_at);
        return 1;
    }
    return corners;
}
