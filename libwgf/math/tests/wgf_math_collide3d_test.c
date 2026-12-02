#include <math.h>
#include <stdio.h>

#include "wgf_collide3d.h"

/* 3D collision as plain math: points, box and sphere overlaps with their normals and depths,
 * and rays against a sphere, a box, and a triangle, missing, meeting, and starting inside. */

static int failures;

static void expect(int ok, const char *what)
{
    if (!ok) {
        printf("FAIL: %s\n", what);
        failures++;
    }
}

static int near(float a, float b)
{
    return fabsf(a - b) < 1e-4f;
}

int main(void)
{
    float hit[8];
    const float triangle[9] = {0, 0, 5, 4, 0, 5, 0, 4, 5};
    expect(wgf_collide3d_point_in_box(1, 1, 1, 0, 0, 0, 2, 2, 2) &&
               !wgf_collide3d_point_in_box(3, 1, 1, 0, 0, 0, 2, 2, 2),
           "a point in a box, and out");
    expect(wgf_collide3d_point_in_sphere(0, 1, 0, 0, 0, 0, 1) && !wgf_collide3d_point_in_sphere(0, 1.1f, 0, 0, 0, 0, 1),
           "a point in a sphere, and out");
    expect(wgf_collide3d_box_box(0, 0, 0, 2, 2, 2, 1.5f, 0, 0, 3.5f, 2, 2, hit, 8) && near(hit[0], -1) &&
               near(hit[3], 0.5f),
           "boxes: out along the least overlap, toward a's side");
    expect(!wgf_collide3d_box_box(0, 0, 0, 1, 1, 1, 1, 0, 0, 2, 1, 1, NULL, 0), "boxes touching: apart");
    expect(wgf_collide3d_sphere_sphere(0, 0, 0, 1, 0, 0, 1.5f, 1, hit, 8) && near(hit[2], -1) && near(hit[3], 0.5f) &&
               near(hit[6], 0.5f),
           "spheres: out of the second, as deep as they overlap, at its surface");
    expect(wgf_collide3d_sphere_box(0, 3, 0, 1.5f, -1, -1, -1, 1, 2, 1, hit, 8) && near(hit[1], 1) &&
               near(hit[3], 0.5f) && near(hit[5], 2),
           "a sphere over a box: out of its top");
    expect(wgf_collide3d_sphere_box(0, 1.8f, 0, 0.5f, -1, -1, -1, 1, 2, 1, hit, 8) && near(hit[1], 1) &&
               near(hit[3], 0.7f),
           "its center inside: out through the nearest face");
    expect(wgf_collide3d_ray_sphere(-5, 0, 0, 2, 0, 0, 0, 0, 0, 1, hit, 8) && near(hit[7], 2) && near(hit[4], -1) &&
               near(hit[0], -1),
           "a ray meeting a sphere: two of its direction's lengths along, its normal facing back");
    expect(!wgf_collide3d_ray_sphere(-5, 2, 0, 1, 0, 0, 0, 0, 0, 1, NULL, 0) &&
               !wgf_collide3d_ray_sphere(5, 0, 0, 1, 0, 0, 0, 0, 0, 1, NULL, 0),
           "beside it, or pointed away: none");
    expect(wgf_collide3d_ray_sphere(0, 0, 0, 1, 0, 0, 0, 0, 0, 1, hit, 8) && near(hit[7], 0),
           "starting inside: at once");
    expect(wgf_collide3d_ray_box(0, 5, 0, 0, -1, 0, -1, -1, -1, 1, 1, 1, hit, 8) && near(hit[7], 4) &&
               near(hit[1], 1) && near(hit[5], 1),
           "a ray down onto a box's top");
    expect(!wgf_collide3d_ray_box(3, 5, 0, 0, -1, 0, -1, -1, -1, 1, 1, 1, NULL, 0), "beside it: none");
    expect(wgf_collide3d_ray_triangle(1, 1, 0, 0, 0, 1, triangle, 9, hit, 8) && near(hit[7], 5) && near(hit[2], -1) &&
               near(hit[6], 5),
           "a ray through a triangle: its normal facing the ray");
    expect(!wgf_collide3d_ray_triangle(3, 3, 0, 0, 0, 1, triangle, 9, NULL, 0) &&
               !wgf_collide3d_ray_triangle(1, 1, 0, 1, 0, 0, triangle, 9, NULL, 0) &&
               !wgf_collide3d_ray_triangle(1, 1, 0, 0, 0, 1, triangle, 6, NULL, 0),
           "past its edge, parallel to it, too few points: none");

    { /* sweeps */
        expect(wgf_collide3d_sweep_box_box(0, 0, 0, 1, 1, 1, 4, 0, 0, 3, 0, 0, 4, 1, 1, hit, 8) && near(hit[7], 0.5f) &&
                   near(hit[0], -1) && near(hit[4], 2),
               "a box swept into another: half way, its least corner at 2, out toward -x");
        expect(!wgf_collide3d_sweep_box_box(0, 0, 0, 1, 1, 1, 1, 0, 0, 3, 0, 0, 4, 1, 1, NULL, 0),
               "a move too short to reach it: none");
        expect(wgf_collide3d_sweep_box_box(0, 0, 0, 2, 2, 2, 1, 0, 0, 1, 1, 1, 3, 3, 3, hit, 8) && near(hit[7], 0) &&
                   near(hit[0], 0) && near(hit[1], 0) && near(hit[2], 0),
               "overlapping already: at once, without a normal");
        expect(!wgf_collide3d_sweep_box_box(0, 0, 0, 1, 1, 1, -1, 0, 0, 1, 0, 0, 2, 1, 1, NULL, 0),
               "touching and moving away: none");
        expect(wgf_collide3d_sweep_sphere_sphere(0, 0, 0, 1, 0, 0, 10, 0, 0, 5, 1, hit, 8) && near(hit[7], 0.3f) &&
                   near(hit[2], -1) && near(hit[6], 3),
               "a sphere swept into another: its center 3 along, out toward -z");
        expect(!wgf_collide3d_sweep_sphere_sphere(0, 0, 0, 1, 0, 0, 2, 0, 0, 5, 1, NULL, 0), "too short: none");
    }

    { /* move and slide against boxes */
        const float floor_wall[12] = {-10, -1, -10, 10, 0, 10, /* a floor, its top at 0 */
                                      3, 0, -10, 4, 5, 10}; /* a wall, its -x side at 3 */
        float out[9];
        expect(wgf_collide3d_move_boxes(0, 0.5f, 0, 1, 1.5f, 1, 0, -2, 0, floor_wall, 12, out, 9) && near(out[1], 0) &&
                   out[5] == 1 && out[6] == 0,
               "falling onto the floor: standing on it (its -y side met)");
        expect(wgf_collide3d_move_boxes(0, 0, 0, 1, 1, 1, 5, -1, 2, floor_wall, 12, out, 9) && near(out[0], 2) &&
                   near(out[2], 2) && near(out[1], 0) && out[4] == 1 && out[5] == 1,
               "into the wall along the floor: stopped at the wall, slid along z, standing");
        expect(wgf_collide3d_move_boxes(0, -0.5f, 0, 1, 0.5f, 1, 3, 0, 0, floor_wall, 12, out, 9) && near(out[0], 0),
               "starting inside the floor: left where it is");
        expect(!wgf_collide3d_move_boxes(0, 0, 0, 1, 1, 1, 1, 0, 0, floor_wall, 12, NULL, 0), "no out: false");
        expect(wgf_collide3d_move_boxes(0, 0, 0, 1, 1, 1, 1, 2, 3, NULL, 0, out, 3) && near(out[0], 1) &&
                   near(out[1], 2) && near(out[2], 3),
               "no solids: the whole move");
    }

    { /* move and slide against a grid: 3 columns, 2 rows, 2 levels; the lower level solid, a pillar above */
        const int cells[12] = {1, 1, 1, 1, 1, 1, /* level 0 */
                               0, 0, 1, 0, 0, 0}; /* level 1: column 2, row 0 */
        float out[9];
        expect(wgf_collide3d_move_cells(0.25f, 1.5f, 0.25f, 0.75f, 2.5f, 0.75f, 0, -3, 0, 1, cells, 12, 3, 2, out, 9) &&
                   near(out[1], 1) && out[5] == 1,
               "falling onto the grid's lower level: standing on its top, at 1");
        expect(wgf_collide3d_move_cells(0.25f, 1, 0.25f, 0.75f, 2, 0.75f, 3, 0, 0, 1, cells, 12, 3, 2, out, 9) &&
                   near(out[0], 1.5f) && out[4] == 1,
               "running into the pillar: stopped at its -x side");
        expect(wgf_collide3d_move_cells(0.25f, 1, 1.25f, 0.75f, 2, 1.75f, 3, 0, 0, 1, cells, 12, 3, 2, out, 9) &&
                   near(out[0], 3.25f) && out[4] == 0,
               "a row over, past the pillar: off the grid's edge, open");
        expect(wgf_collide3d_move_cells(0.25f, 1, 0.25f, 0.75f, 2, 0.75f, 0, 5, 0, 1, cells, 12, 3, 2, out, 9) &&
                   near(out[1], 6) && out[6] == 0,
               "up out of the grid: open above it");
        expect(wgf_collide3d_move_cells(0, 0, 0, 1, 1, 1, 2, 0, 0, 1, NULL, 0, 3, 2, out, 9) && near(out[0], 2),
               "no grid: the whole move");
    }
    if (failures == 0) printf("wgf_math_collide3d_test: all passed\n");
    return failures == 0 ? 0 : 1;
}
