#include "maze_logic.h"
#include <assert.h>
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#define BOARD 466.0f

static maze_state m;
static maze_rect rects[MAZE_MAX_WALL_RECTS];

static bool open_between(int row, int col, int dir)
{
    static const int dr[4] = {-1, 0, 1, 0}, dc[4] = {0, 1, 0, -1};
    static const uint8_t wall[4] = {MAZE_WALL_TOP, MAZE_WALL_RIGHT, MAZE_WALL_BOTTOM, MAZE_WALL_LEFT};
    int nr = row + dr[dir], nc = col + dc[dir];
    return nr >= 0 && nr < m.size && nc >= 0 && nc < m.size && m.valid[nr][nc] && !(m.walls[row][col] & wall[dir]);
}

/* Shortest start-goal cell path; returns its length in cells. */
static int path(int *rows, int *cols)
{
    int n = m.size, prev[MAZE_MAX_SIZE * MAZE_MAX_SIZE], queue[MAZE_MAX_SIZE * MAZE_MAX_SIZE], head = 0, tail = 0;
    static const int dr[4] = {-1, 0, 1, 0}, dc[4] = {0, 1, 0, -1};
    for (int i = 0; i < n * n; i++) prev[i] = -2;
    int start = m.start_row * n + m.start_col, goal = m.goal_row * n + m.goal_col;
    prev[start] = -1; queue[tail++] = start;
    while (head < tail) {
        int c = queue[head++];
        for (int d = 0; d < 4; d++) {
            if (!open_between(c / n, c % n, d)) continue;
            int next = (c / n + dr[d]) * n + c % n + dc[d];
            if (prev[next] != -2) continue;
            prev[next] = c; queue[tail++] = next;
        }
    }
    assert(prev[goal] != -2);
    int len = 0, rev[MAZE_MAX_SIZE * MAZE_MAX_SIZE];
    for (int c = goal; c != -1; c = prev[c]) rev[len++] = c;
    for (int i = 0; i < len; i++) { rows[i] = rev[len - 1 - i] / n; cols[i] = rev[len - 1 - i] % n; }
    return len;
}

static void check_layout(maze_level level, uint32_t seed)
{
    assert(maze_generate(&m, level, BOARD, seed));
    float c = BOARD / 2;
    int valid = 0;
    for (int r = 0; r < m.size; r++)
        for (int col = 0; col < m.size; col++) {
            if (!m.valid[r][col]) continue;
            valid++;
            /* Every playable cell lies inside the round screen. */
            for (int corner = 0; corner < 4; corner++) {
                float x = (col + (corner & 1)) * m.cell - c, y = (r + (corner >> 1)) * m.cell - c;
                assert(sqrtf(x * x + y * y) < BOARD / 2);
            }
            /* Walls agree from both sides. */
            if (r + 1 < m.size && m.valid[r + 1][col])
                assert(!(m.walls[r][col] & MAZE_WALL_BOTTOM) == !(m.walls[r + 1][col] & MAZE_WALL_TOP));
            if (col + 1 < m.size && m.valid[r][col + 1])
                assert(!(m.walls[r][col] & MAZE_WALL_RIGHT) == !(m.walls[r][col + 1] & MAZE_WALL_LEFT));
        }
    assert(valid > m.size * m.size / 2);
    assert(m.valid[m.start_row][m.start_col] && m.valid[m.goal_row][m.goal_col]);
    assert(m.solution_len >= m.size);
    unsigned count = maze_wall_rects(&m, rects, MAZE_MAX_WALL_RECTS);
    assert(count > 0 && count < MAZE_MAX_WALL_RECTS);
}

/* Steer the ball cell by cell along the solution with tilt alone: the
 * physics must never let it through a wall or out of the circle, and must
 * not trap it at corners. */
static float play(maze_level level, uint32_t seed)
{
    assert(maze_generate(&m, level, BOARD, seed));
    int rows[MAZE_MAX_SIZE * MAZE_MAX_SIZE], cols[MAZE_MAX_SIZE * MAZE_MAX_SIZE];
    int len = path(rows, cols), target = 1;
    float t = 0, dt = 0.02f, c = BOARD / 2;
    while (!maze_won(&m)) {
        assert(t < 300);
        int cr = (int)(m.ball_y / m.cell), cc = (int)(m.ball_x / m.cell);
        assert(m.valid[cr][cc]);
        float dx = m.ball_x - c, dy = m.ball_y - c;
        assert(sqrtf(dx * dx + dy * dy) + m.ball_r <= BOARD / 2);
        for (int i = target; i < len; i++) if (rows[i] == cr && cols[i] == cc) target = i + 1 < len ? i + 1 : i;
        float tx = (cols[target] + 0.5f) * m.cell - m.ball_x, ty = (rows[target] + 0.5f) * m.cell - m.ball_y;
        float dist = sqrtf(tx * tx + ty * ty) + 1e-3f;
        /* Gentle tilt toward the next cell centre, braking against velocity. */
        float ax = 0.25f * tx / dist - 0.02f * m.vx, ay = 0.25f * ty / dist - 0.02f * m.vy;
        int before_r = cr, before_c = cc;
        maze_step(&m, ax, ay, dt);
        int after_r = (int)(m.ball_y / m.cell), after_c = (int)(m.ball_x / m.cell);
        /* Moving to a neighbour cell needs an open wall between them. */
        if (after_r != before_r || after_c != before_c) {
            assert(abs(after_r - before_r) + abs(after_c - before_c) == 1);
            int dir = after_r < before_r ? 0 : after_c > before_c ? 1 : after_r > before_r ? 2 : 3;
            assert(open_between(before_r, before_c, dir));
        }
        t += dt;
    }
    return t;
}

static void check_tilt(void)
{
    maze_tilt tilt; float ax, ay;
    /* Flat: tipping the right edge down rolls the ball right. */
    assert(maze_tilt_calibrate(&tilt, (maze_vec3){0, 0, 1}));
    for (int i = 0; i < 30; i++) maze_tilt_apply(&tilt, (maze_vec3){0.2f, 0, 0.98f}, &ax, &ay);
    assert(ax > 0.19f && fabsf(ay) < 0.01f);
    /* Upright: tipping the top away from the viewer rolls the ball up. */
    assert(maze_tilt_calibrate(&tilt, (maze_vec3){0, 1, 0}));
    for (int i = 0; i < 30; i++) maze_tilt_apply(&tilt, (maze_vec3){0, 0.98f, 0.2f}, &ax, &ay);
    assert(ay < -0.19f && fabsf(ax) < 0.01f);
    for (int i = 0; i < 30; i++) maze_tilt_apply(&tilt, (maze_vec3){-0.2f, 0.98f, 0}, &ax, &ay);
    assert(ax < -0.19f);
    /* Same flat case with the opposite z sign still keeps y the right way up. */
    assert(maze_tilt_calibrate(&tilt, (maze_vec3){0, 0, -1}));
    for (int i = 0; i < 30; i++) maze_tilt_apply(&tilt, (maze_vec3){0, 0.2f, -0.98f}, &ax, &ay);
    assert(ay > 0.19f);
    /* Sideways and resting still: dead zone gives no drift. */
    assert(maze_tilt_calibrate(&tilt, (maze_vec3){1, 0, 0}));
    for (int i = 0; i < 30; i++) maze_tilt_apply(&tilt, (maze_vec3){1, 0.01f, 0}, &ax, &ay);
    assert(ax == 0 && ay == 0);
    /* Free fall or a broken read is refused. */
    assert(!maze_tilt_calibrate(&tilt, (maze_vec3){0, 0, 0.1f}));
}

int main(void)
{
    static const char *names[] = {"easy", "normal", "hard"};
    for (maze_level level = MAZE_EASY; level < MAZE_LEVELS; level++) {
        float worst = 0;
        int min_len = 1000;
        for (uint32_t seed = 1; seed <= 300; seed++) {
            check_layout(level, seed * 2654435761u);
            if (m.solution_len < min_len) min_len = m.solution_len;
        }
        for (uint32_t seed = 1; seed <= 40; seed++) {
            float t = play(level, seed * 40503u + 17);
            if (t > worst) worst = t;
        }
        maze_generate(&m, level, BOARD, 99);
        printf("maze %s: %dx%d cells, cell %.1f px, ball r %.1f, wall rects %u, shortest path >= %d, autopilot worst %.1f s\n",
               names[level], m.size, m.size, m.cell, m.ball_r, maze_wall_rects(&m, rects, MAZE_MAX_WALL_RECTS),
               min_len, worst);
    }
    check_tilt();
    puts("Maze logic: layouts, wall collisions and tilt calibration passed");
    return 0;
}
