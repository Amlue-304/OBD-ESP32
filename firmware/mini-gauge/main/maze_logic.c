/* Maze generation, collision and ball physics adapted from ESP32Watch-Maze
 * (components/maze_game/maze_game.c, commit 428433f), Copyright (c) 2026
 * Alex Navarro, MIT License: see THIRD_PARTY_NOTICES.md. Changes: square
 * grid fitted to a round screen, no LVGL or ESP-IDF calls, tilt calibration
 * for any holding angle, merged wall rectangles for drawing. */
#include "maze_logic.h"
#include <math.h>
#include <stddef.h>
#include <stdlib.h>
#include <string.h>

#define ALL_WALLS (MAZE_WALL_TOP | MAZE_WALL_RIGHT | MAZE_WALL_BOTTOM | MAZE_WALL_LEFT)
#define RIM_MARGIN 8.0f
#define ATTEMPTS 48

typedef struct { int size, branch_percent; float ball_factor; } level_config;
static const level_config LEVELS[MAZE_LEVELS] = {
    [MAZE_EASY] = {11, 25, 0.30f},
    [MAZE_NORMAL] = {15, 40, 0.28f},
    [MAZE_HARD] = {19, 55, 0.26f},
};

static int clamp_int(int v, int lo, int hi) { return v < lo ? lo : v > hi ? hi : v; }
static float clamp_float(float v, float lo, float hi) { return v < lo ? lo : v > hi ? hi : v; }

static uint32_t next_rand(maze_state *m)
{
    uint32_t x = m->rng;
    x ^= x << 13; x ^= x >> 17; x ^= x << 5;
    m->rng = x ? x : 0x4d595df4U;
    return m->rng;
}
static int rand_range(maze_state *m, int limit) { return limit <= 1 ? 0 : (int)(next_rand(m) % (uint32_t)limit); }

static bool cell_valid(const maze_state *m, int row, int col)
{
    return row >= 0 && row < m->size && col >= 0 && col < m->size && m->valid[row][col];
}
static float cell_left(const maze_state *m, int col) { return (float)col * m->cell; }
static float cell_right(const maze_state *m, int col) { return (float)(col + 1) * m->cell; }
static float cell_top(const maze_state *m, int row) { return (float)row * m->cell; }
static float cell_bottom(const maze_state *m, int row) { return (float)(row + 1) * m->cell; }

/* The play area is the screen's circle, less a rim. */
static bool inside_circle(const maze_state *m, float x, float y, float margin)
{
    float c = m->board * 0.5f, r = m->play_radius - margin;
    if (r <= 0) return false;
    float dx = x - c, dy = y - c;
    return dx * dx + dy * dy <= r * r;
}
static bool cell_inside(const maze_state *m, int row, int col)
{
    float cx = ((float)col + 0.5f) * m->cell, cy = ((float)row + 0.5f) * m->cell;
    float q = m->cell * 0.25f, margin = m->ball_r + m->wall_half * 2.0f + 2.0f;
    return inside_circle(m, cx, cy, margin) && inside_circle(m, cx - q, cy - q, margin) &&
           inside_circle(m, cx + q, cy - q, margin) && inside_circle(m, cx - q, cy + q, margin) &&
           inside_circle(m, cx + q, cy + q, margin);
}

static const int ROW_STEP[4] = {-1, 0, 1, 0}, COL_STEP[4] = {0, 1, 0, -1};
static const uint8_t WALL_FOR_DIR[4] = {MAZE_WALL_TOP, MAZE_WALL_RIGHT, MAZE_WALL_BOTTOM, MAZE_WALL_LEFT};
static const uint8_t OPPOSITE_WALL[4] = {MAZE_WALL_BOTTOM, MAZE_WALL_LEFT, MAZE_WALL_TOP, MAZE_WALL_RIGHT};

/* Start and goal sit at opposite ends of the round board's diagonal. */
static bool find_corner_cell(maze_state *m, int corner, int *out_row, int *out_col)
{
    for (int dist = 0; dist < 2 * m->size; ++dist) {
        int count = 0;
        for (int row = 0; row < m->size; ++row)
            for (int col = 0; col < m->size; ++col) {
                int r = corner & 2 ? m->size - 1 - row : row, c = corner & 1 ? m->size - 1 - col : col;
                if (!cell_valid(m, row, col) || r + c != dist) continue;
                if (rand_range(m, ++count) == 0) { *out_row = row; *out_col = col; }
            }
        if (count) return true;
    }
    return false;
}

static void carve(maze_state *m, int branch_percent)
{
    static int16_t active_rows[MAZE_MAX_SIZE * MAZE_MAX_SIZE], active_cols[MAZE_MAX_SIZE * MAZE_MAX_SIZE];
    bool visited[MAZE_MAX_SIZE][MAZE_MAX_SIZE] = {{false}};
    int active = 0;
    visited[m->start_row][m->start_col] = true;
    active_rows[active] = (int16_t)m->start_row; active_cols[active++] = (int16_t)m->start_col;
    while (active > 0) {
        int index = rand_range(m, 100) < branch_percent ? rand_range(m, active) : active - 1;
        int row = active_rows[index], col = active_cols[index], dirs[4], count = 0;
        for (int dir = 0; dir < 4; ++dir) {
            int nr = row + ROW_STEP[dir], nc = col + COL_STEP[dir];
            if (cell_valid(m, nr, nc) && !visited[nr][nc]) dirs[count++] = dir;
        }
        if (!count) {
            active_rows[index] = active_rows[active - 1]; active_cols[index] = active_cols[active - 1];
            --active;
            continue;
        }
        int dir = dirs[rand_range(m, count)], nr = row + ROW_STEP[dir], nc = col + COL_STEP[dir];
        m->walls[row][col] &= (uint8_t)~WALL_FOR_DIR[dir];
        m->walls[nr][nc] &= (uint8_t)~OPPOSITE_WALL[dir];
        visited[nr][nc] = true;
        active_rows[active] = (int16_t)nr; active_cols[active++] = (int16_t)nc;
    }
}

static bool can_move(const maze_state *m, int row, int col, int dir)
{
    return cell_valid(m, row, col) && cell_valid(m, row + ROW_STEP[dir], col + COL_STEP[dir]) &&
           !(m->walls[row][col] & WALL_FOR_DIR[dir]);
}

/* Every cell reachable; returns the start-goal path length (-1 if not). */
static int solution_length(const maze_state *m, int *dead_ends, int *valid_count)
{
    static int16_t queue[MAZE_MAX_SIZE * MAZE_MAX_SIZE], distance[MAZE_MAX_SIZE * MAZE_MAX_SIZE];
    int n = m->size, valid = 0, dead = 0, head = 0, tail = 0, reached = 0;
    for (int i = 0; i < n * n; ++i) distance[i] = -1;
    for (int row = 0; row < n; ++row)
        for (int col = 0; col < n; ++col) {
            if (!cell_valid(m, row, col)) continue;
            ++valid;
            int open = 0;
            for (int dir = 0; dir < 4; ++dir) open += can_move(m, row, col, dir);
            dead += open == 1;
        }
    int start = m->start_row * n + m->start_col;
    queue[tail++] = (int16_t)start; distance[start] = 0;
    while (head < tail) {
        int index = queue[head++], row = index / n, col = index % n;
        ++reached;
        for (int dir = 0; dir < 4; ++dir) {
            if (!can_move(m, row, col, dir)) continue;
            int next = (row + ROW_STEP[dir]) * n + col + COL_STEP[dir];
            if (distance[next] >= 0) continue;
            distance[next] = (int16_t)(distance[index] + 1);
            queue[tail++] = (int16_t)next;
        }
    }
    *dead_ends = dead; *valid_count = valid;
    return reached == valid ? distance[m->goal_row * n + m->goal_col] : -1;
}

static bool build(maze_state *m, const level_config *cfg, uint32_t seed)
{
    m->rng = seed ? seed : 0x8badf00dU;
    for (int row = 0; row < m->size; ++row)
        for (int col = 0; col < m->size; ++col) {
            m->walls[row][col] = ALL_WALLS;
            m->valid[row][col] = cell_inside(m, row, col);
        }
    int corner = rand_range(m, 4);
    if (!find_corner_cell(m, corner, &m->start_row, &m->start_col) ||
        !find_corner_cell(m, 3 - corner, &m->goal_row, &m->goal_col)) return false;
    carve(m, cfg->branch_percent);
    return true;
}

bool maze_generate(maze_state *m, maze_level level, float board_px, uint32_t seed)
{
    if (level >= MAZE_LEVELS) level = MAZE_NORMAL;
    const level_config *cfg = &LEVELS[level];
    memset(m, 0, sizeof *m);
    m->size = cfg->size;
    m->board = board_px;
    m->cell = board_px / (float)cfg->size;
    m->play_radius = board_px * 0.5f - RIM_MARGIN;
    int thickness = clamp_int((int)lroundf(m->cell * 0.12f), 2, 6);
    if (thickness & 1) ++thickness;
    m->wall_half = (float)thickness * 0.5f;
    m->ball_r = (float)lroundf(m->cell * cfg->ball_factor * 2.0f) * 0.5f;
    m->hole_r = (float)lroundf(m->ball_r * 2.2f) * 0.5f;

    /* Keep the first layout that is long and branchy enough; otherwise the
     * longest connected one seen. */
    uint32_t rng = seed ? seed : 0x8badf00dU, best_seed = 0;
    int best_len = -1, min_len = cfg->size + cfg->size / 2;
    for (int attempt = 0; attempt < ATTEMPTS; ++attempt) {
        rng ^= rng << 13; rng ^= rng >> 17; rng ^= rng << 5;
        if (!build(m, cfg, rng)) continue;
        int dead, valid, len = solution_length(m, &dead, &valid);
        if (len > best_len) { best_len = len; best_seed = rng; }
        if (len >= min_len && dead >= valid / 8) { best_seed = rng; best_len = len; break; }
    }
    if (best_len < 0 || !build(m, cfg, best_seed)) return false;
    m->solution_len = best_len;
    m->ball_x = ((float)m->start_col + 0.5f) * m->cell;
    m->ball_y = ((float)m->start_row + 0.5f) * m->cell;
    return true;
}

/* ---- collision (per-cell walls, as in the original) ---- */
static bool clip_to_board(const maze_state *m, maze_rect *r)
{
    r->x0 = clamp_float(r->x0, 0, m->board); r->y0 = clamp_float(r->y0, 0, m->board);
    r->x1 = clamp_float(r->x1, 0, m->board); r->y1 = clamp_float(r->y1, 0, m->board);
    return r->x1 > r->x0 && r->y1 > r->y0;
}
static bool invalid_cell_rect(const maze_state *m, int row, int col, maze_rect *r)
{
    if (row < 0 || row >= m->size || col < 0 || col >= m->size || cell_valid(m, row, col)) return false;
    *r = (maze_rect){cell_left(m, col), cell_top(m, row), cell_right(m, col), cell_bottom(m, row)};
    return clip_to_board(m, r);
}
static bool wall_rect(const maze_state *m, int row, int col, uint8_t wall, maze_rect *r)
{
    if (!cell_valid(m, row, col) || !(m->walls[row][col] & wall)) return false;
    float h = m->wall_half, x0 = cell_left(m, col), y0 = cell_top(m, row);
    float x1 = cell_right(m, col), y1 = cell_bottom(m, row);
    switch (wall) {
    case MAZE_WALL_TOP: *r = (maze_rect){x0 - h, y0 - h, x1 + h, y0 + h}; break;
    case MAZE_WALL_LEFT: *r = (maze_rect){x0 - h, y0 - h, x0 + h, y1 + h}; break;
    case MAZE_WALL_BOTTOM:
        if (row != m->size - 1 && cell_valid(m, row + 1, col)) return false;
        *r = (maze_rect){x0 - h, y1 - h, x1 + h, y1 + h}; break;
    case MAZE_WALL_RIGHT:
        if (col != m->size - 1 && cell_valid(m, row, col + 1)) return false;
        *r = (maze_rect){x1 - h, y0 - h, x1 + h, y1 + h}; break;
    default: return false;
    }
    return clip_to_board(m, r);
}

static bool depenetrate(maze_state *m, float *x, float *y, const maze_rect *r)
{
    float radius = m->ball_r, nx = 0, ny = 0, push;
    if (*x >= r->x0 && *x <= r->x1 && *y >= r->y0 && *y <= r->y1) {
        float left = *x - r->x0, right = r->x1 - *x, top = *y - r->y0, bottom = r->y1 - *y;
        float best = left; nx = -1; push = radius + left;
        if (right < best) { best = right; nx = 1; ny = 0; push = radius + right; }
        if (top < best) { best = top; nx = 0; ny = -1; push = radius + top; }
        if (bottom < best) { nx = 0; ny = 1; push = radius + bottom; }
    } else {
        float dx = *x - clamp_float(*x, r->x0, r->x1), dy = *y - clamp_float(*y, r->y0, r->y1);
        float d2 = dx * dx + dy * dy;
        if (d2 >= radius * radius || d2 <= 0.0001f) return false;
        float d = sqrtf(d2);
        nx = dx / d; ny = dy / d; push = radius - d;
    }
    *x += nx * push; *y += ny * push;
    float entering = m->vx * nx + m->vy * ny;
    if (entering < 0) { m->vx -= entering * nx; m->vy -= entering * ny; }
    return true;
}

static void depenetrate_nearby(maze_state *m, float *x, float *y)
{
    static const uint8_t walls[] = {MAZE_WALL_TOP, MAZE_WALL_LEFT, MAZE_WALL_BOTTOM, MAZE_WALL_RIGHT};
    float reach = m->ball_r + m->wall_half + 2.0f;
    for (int iter = 0; iter < 3; ++iter) {
        bool moved = false;
        int c0 = clamp_int((int)floorf((*x - reach) / m->cell) - 1, 0, m->size - 1);
        int c1 = clamp_int((int)floorf((*x + reach) / m->cell) + 1, 0, m->size - 1);
        int r0 = clamp_int((int)floorf((*y - reach) / m->cell) - 1, 0, m->size - 1);
        int r1 = clamp_int((int)floorf((*y + reach) / m->cell) + 1, 0, m->size - 1);
        for (int row = r0; row <= r1; ++row)
            for (int col = c0; col <= c1; ++col) {
                maze_rect r;
                if (invalid_cell_rect(m, row, col, &r)) { moved |= depenetrate(m, x, y, &r); continue; }
                for (size_t i = 0; i < sizeof walls; ++i)
                    if (wall_rect(m, row, col, walls[i], &r)) moved |= depenetrate(m, x, y, &r);
            }
        if (!moved) break;
    }
}

static void resolve(maze_state *m, float tx, float ty, float *out_x, float *out_y)
{
    float radius = m->ball_r, h = m->wall_half, cx = m->ball_x, cy = m->ball_y, rx = tx, ry = ty;
    int row = clamp_int((int)floorf(cy / m->cell), 0, m->size - 1);
    int col = clamp_int((int)floorf(cx / m->cell), 0, m->size - 1);
    if (tx > cx) {
        for (int g = 0; g < 4 && rx + radius > cell_right(m, col) - h; ++g, ++col)
            if (!cell_valid(m, row, col) || !cell_valid(m, row, col + 1) || (m->walls[row][col] & MAZE_WALL_RIGHT)) {
                rx = cell_right(m, col) - radius - h; m->vx = -m->vx * 0.08f; break;
            }
    } else if (tx < cx) {
        for (int g = 0; g < 4 && rx - radius < cell_left(m, col) + h; ++g, --col)
            if (!cell_valid(m, row, col) || !cell_valid(m, row, col - 1) || (m->walls[row][col] & MAZE_WALL_LEFT)) {
                rx = cell_left(m, col) + radius + h; m->vx = -m->vx * 0.08f; break;
            }
    }
    rx = clamp_float(rx, radius + h, m->board - radius - h);
    col = clamp_int((int)floorf(rx / m->cell), 0, m->size - 1);
    row = clamp_int((int)floorf(cy / m->cell), 0, m->size - 1);
    if (ty > cy) {
        for (int g = 0; g < 4 && ry + radius > cell_bottom(m, row) - h; ++g, ++row)
            if (!cell_valid(m, row, col) || !cell_valid(m, row + 1, col) || (m->walls[row][col] & MAZE_WALL_BOTTOM)) {
                ry = cell_bottom(m, row) - radius - h; m->vy = -m->vy * 0.08f; break;
            }
    } else if (ty < cy) {
        for (int g = 0; g < 4 && ry - radius < cell_top(m, row) + h; ++g, --row)
            if (!cell_valid(m, row, col) || !cell_valid(m, row - 1, col) || (m->walls[row][col] & MAZE_WALL_TOP)) {
                ry = cell_top(m, row) + radius + h; m->vy = -m->vy * 0.08f; break;
            }
    }
    ry = clamp_float(ry, radius + h, m->board - radius - h);
    for (int pass = 0; pass < 2; ++pass) {
        if (!inside_circle(m, rx, ry, radius + h + 1.0f)) {
            rx = cx; ry = cy; m->vx *= 0.2f; m->vy *= 0.2f;
        }
        if (pass) break;
        depenetrate_nearby(m, &rx, &ry);
        rx = clamp_float(rx, radius + h, m->board - radius - h);
        ry = clamp_float(ry, radius + h, m->board - radius - h);
    }
    *out_x = rx; *out_y = ry;
}

void maze_step(maze_state *m, float ax, float ay, float dt)
{
    const float base_dt = 0.020f, accel_factor = 780.0f, friction = 0.92f;
    float max_velocity = m->cell * 8.0f;
    if (dt <= 0) return;
    if (dt > 0.100f) dt = base_dt;
    float step_limit = fmaxf(2.0f, m->ball_r * 0.45f);
    int steps = clamp_int((int)ceilf(fmaxf(fabsf(m->vx * dt), fabsf(m->vy * dt)) / step_limit), 1, 5);
    float step_dt = dt / (float)steps, damping = powf(friction, step_dt / base_dt);
    for (int i = 0; i < steps; ++i) {
        m->vx = (m->vx + ax * accel_factor * step_dt) * damping;
        m->vy = (m->vy + ay * accel_factor * step_dt) * damping;
        float speed2 = m->vx * m->vx + m->vy * m->vy;
        if (speed2 > max_velocity * max_velocity) {
            float scale = max_velocity / sqrtf(speed2);
            m->vx *= scale; m->vy *= scale;
        }
        resolve(m, m->ball_x + m->vx * step_dt, m->ball_y + m->vy * step_dt, &m->ball_x, &m->ball_y);
    }
}

bool maze_won(const maze_state *m)
{
    float dx = m->ball_x - ((float)m->goal_col + 0.5f) * m->cell;
    float dy = m->ball_y - ((float)m->goal_row + 0.5f) * m->cell;
    float r = m->ball_r * 0.75f;
    return dx * dx + dy * dy <= r * r;
}

/* ---- drawing: runs of wall segments merged into long rectangles ---- */
static bool h_wall(const maze_state *m, int boundary, int col)
{
    return (cell_valid(m, boundary, col) && (m->walls[boundary][col] & MAZE_WALL_TOP)) ||
           (cell_valid(m, boundary - 1, col) && (m->walls[boundary - 1][col] & MAZE_WALL_BOTTOM));
}
static bool v_wall(const maze_state *m, int row, int boundary)
{
    return (cell_valid(m, row, boundary) && (m->walls[row][boundary] & MAZE_WALL_LEFT)) ||
           (cell_valid(m, row, boundary - 1) && (m->walls[row][boundary - 1] & MAZE_WALL_RIGHT));
}
unsigned maze_wall_rects(const maze_state *m, maze_rect *out, unsigned max)
{
    unsigned count = 0;
    float h = m->wall_half;
    for (int b = 0; b <= m->size; ++b)
        for (int i = 0; i < m->size;) {
            if (!h_wall(m, b, i)) { ++i; continue; }
            int end = i;
            while (end + 1 < m->size && h_wall(m, b, end + 1)) ++end;
            if (count < max) out[count++] = (maze_rect){i * m->cell - h, b * m->cell - h, (end + 1) * m->cell + h, b * m->cell + h};
            i = end + 1;
        }
    for (int b = 0; b <= m->size; ++b)
        for (int i = 0; i < m->size;) {
            if (!v_wall(m, i, b)) { ++i; continue; }
            int end = i;
            while (end + 1 < m->size && v_wall(m, end + 1, b)) ++end;
            if (count < max) out[count++] = (maze_rect){b * m->cell - h, i * m->cell - h, b * m->cell + h, (end + 1) * m->cell + h};
            i = end + 1;
        }
    return count;
}

/* ---- tilt ---- */
static float dot(maze_vec3 a, maze_vec3 b) { return a.x * b.x + a.y * b.y + a.z * b.z; }
static maze_vec3 scale(maze_vec3 a, float s) { return (maze_vec3){a.x * s, a.y * s, a.z * s}; }
static maze_vec3 sub(maze_vec3 a, maze_vec3 b) { return (maze_vec3){a.x - b.x, a.y - b.y, a.z - b.z}; }
static maze_vec3 cross(maze_vec3 a, maze_vec3 b)
{
    return (maze_vec3){a.y * b.z - a.z * b.y, a.z * b.x - a.x * b.z, a.x * b.y - a.y * b.x};
}

bool maze_tilt_calibrate(maze_tilt *t, maze_vec3 rest)
{
    memset(t, 0, sizeof *t);
    float length = sqrtf(dot(rest, rest));
    if (length < 0.5f || length > 1.5f) return false;
    maze_vec3 r = scale(rest, 1.0f / length), x = {1, 0, 0}, y = {0, 1, 0};
    /* u: screen x with the resting gravity removed; v completes the plane.
     * Flat (r = z): u = x, v = y. Upright (r = y): u = x, v = -z, so
     * tipping the top away rolls the ball up, as tipping it down does flat. */
    maze_vec3 u = sub(x, scale(r, dot(x, r))), v;
    float ul = sqrtf(dot(u, u));
    if (ul >= 0.3f) {
        u = scale(u, 1.0f / ul);
        v = cross(r, u);
        if (dot(v, y) < -0.3f) v = scale(v, -1.0f);
    } else {
        v = sub(y, scale(r, dot(y, r)));
        v = scale(v, 1.0f / sqrtf(dot(v, v)));
        u = cross(v, r);
    }
    t->rest = rest; t->u = u; t->v = v; t->ready = true;
    return true;
}

void maze_tilt_apply(maze_tilt *t, maze_vec3 gravity, float *ax, float *ay)
{
    const float alpha = 0.28f, deadzone = 0.025f;
    *ax = *ay = 0;
    if (!t->ready) return;
    maze_vec3 d = sub(gravity, t->rest);
    t->sx += alpha * (dot(d, t->u) - t->sx);
    t->sy += alpha * (dot(d, t->v) - t->sy);
    *ax = fabsf(t->sx) < deadzone ? 0 : t->sx;
    *ay = fabsf(t->sy) < deadzone ? 0 : t->sy;
}
