/* Adapted from MotoNav firmware 1.75 v7.8.11 rasterRows (16x16 block
 * addressing, 16.16 per-pixel increments, circle-only rows); see
 * third_party/MOTONAV_LICENSE. Changes: samples a ring of 256 px grid tiles
 * with per-tile palettes instead of one 4-bit raster; screen-space anchor and
 * zoom parameters; projection helper for overlays. */
#include "map_frame.h"
#include <math.h>
#include <string.h>

#define HALF (MAP_FRAME_TABLE / 2)
#define TABLE_PIXELS (MAP_FRAME_TABLE * MAP_GRID_PIXELS)
#define ONE 65536.0

static int32_t wrap(int64_t x, uint32_t n)
{
    int64_t v = x % n;
    return (int32_t)(v < 0 ? v + n : v);
}

bool map_frame_prepare(map_frame_job *job, const map_frame_params *p)
{
    if (!job || !p) return false;
    memset(job, 0, sizeof(*job));
    uint32_t count = map_grid_count(p->profile.reference_latitude, p->profile.width);
    if (!p->ring || !count || !(p->zoom >= .25f && p->zoom <= 4.f) || !isfinite(p->heading_deg) ||
        !isfinite(p->center_x) || !isfinite(p->center_y) || p->radius == 0 || p->radius > MAP_FRAME_SIZE / 2)
        return false;
    double world = (double)count * MAP_GRID_PIXELS;
    double cx = fmod(p->center_x, world);
    if (cx < 0) cx += world;
    double cy = p->center_y;
    int64_t tx = (int64_t)floor(cx / MAP_GRID_PIXELS), ty = (int64_t)floor(cy / MAP_GRID_PIXELS);
    job->p = *p;
    job->p.center_x = cx;
    map_grid_key key = p->profile;
    for (int j = 0; j < MAP_FRAME_TABLE; j++) {
        int64_t y = ty + j - HALF;
        for (int i = 0; i < MAP_FRAME_TABLE; i++) {
            if (y < 0 || y >= count) continue;
            key.x = wrap(tx + i - HALF, count);
            key.y = (int32_t)y;
            job->tiles[j][i] = map_ring_find(p->ring, &key);
        }
    }
    /* Inverse camera: screen offset (dx,dy) -> tile pixels, MotoNav sign convention. */
    double angle = p->heading_deg * 3.14159265358979323846 / 180.0, inv = 1.0 / p->zoom;
    double c = cos(angle) * inv, s = sin(angle) * inv;
    double ou = cx - (double)(tx - HALF) * MAP_GRID_PIXELS, ov = cy - (double)(ty - HALF) * MAP_GRID_PIXELS;
    double dx = .5 - p->anchor_x, dy = .5 - p->anchor_y;
    job->u0 = (int32_t)llround((ou + dx * c - dy * s) * ONE);
    job->v0 = (int32_t)llround((ov + dx * s + dy * c) * ONE);
    job->du_dx = (int32_t)llround(c * ONE);
    job->dv_dx = (int32_t)llround(s * ONE);
    job->du_dy = (int32_t)llround(-s * ONE);
    job->dv_dy = (int32_t)llround(c * ONE);
    double reach = p->radius * inv + MAP_GRID_PIXELS;
    for (int j = 0; j < MAP_FRAME_TABLE; j++)
        for (int i = 0; i < MAP_FRAME_TABLE; i++) {
            double ex = (i + .5) * MAP_GRID_PIXELS - ou, ey = (j + .5) * MAP_GRID_PIXELS - ov;
            if (!job->tiles[j][i] && ex * ex + ey * ey < reach * reach) job->missing++;
        }
    job->ready = true;
    return true;
}

void map_frame_rows(const map_frame_job *job, uint16_t *frame, int y0, int y1)
{
    if (!job || !job->ready || !frame) return;
    const int size = MAP_FRAME_SIZE, center = MAP_FRAME_SIZE / 2;
    const float r = (float)job->p.radius;
    const uint16_t outside = job->p.outside;
    if (y0 < 0) y0 = 0;
    if (y1 > size) y1 = size;
    for (int y = y0; y < y1; y++) {
        float dy = y + .5f - center;
        if (fabsf(dy) >= r) continue;
        float half = sqrtf(r * r - dy * dy);
        int xa = (int)ceilf(center - half - .5f), xb = (int)floorf(center + half - .5f);
        if (xa < 0) xa = 0;
        if (xb > size - 1) xb = size - 1;
        int32_t u = job->u0 + job->du_dx * xa + job->du_dy * y;
        int32_t v = job->v0 + job->dv_dx * xa + job->dv_dy * y;
        uint16_t *row = frame + (size_t)y * size;
        const map_ring_tile *tile = NULL;
        int32_t tile_u = -1, tile_v = -1;
        for (int x = xa; x <= xb; x++, u += job->du_dx, v += job->dv_dx) {
            int32_t ui = u >> 16, vi = v >> 16;
            if ((uint32_t)ui >= TABLE_PIXELS || (uint32_t)vi >= TABLE_PIXELS) { row[x] = outside; continue; }
            int32_t cu = ui >> 8, cv = vi >> 8;
            if (cu != tile_u || cv != tile_v) { tile = job->tiles[cv][cu]; tile_u = cu; tile_v = cv; }
            row[x] = tile ? tile->palette[tile->indices[map_ring_block_offset(ui & 255, vi & 255)]] : outside;
        }
    }
}

void map_frame_project(const map_frame_job *job, double grid_x, double grid_y, float *sx, float *sy)
{
    if (!job || !sx || !sy) return;
    uint32_t count = map_grid_count(job->p.profile.reference_latitude, job->p.profile.width);
    double world = (double)count * MAP_GRID_PIXELS;
    double ex = grid_x - job->p.center_x, ey = grid_y - job->p.center_y;
    if (world > 0) { ex = fmod(ex, world); if (ex > world / 2) ex -= world; if (ex < -world / 2) ex += world; }
    double angle = job->p.heading_deg * 3.14159265358979323846 / 180.0;
    double c = cos(angle), s = sin(angle);
    *sx = (float)(job->p.anchor_x + (ex * c + ey * s) * job->p.zoom);
    *sy = (float)(job->p.anchor_y + (-ex * s + ey * c) * job->p.zoom);
}
