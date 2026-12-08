#pragma once
#include <stdbool.h>
#include <stdint.h>

/* Tilt maze for the round screen: grid generation, ball physics and the
 * mapping from accelerometer readings to in-screen tilt. No LVGL, no ESP-IDF,
 * so the host tests run it directly. Adapted from ESP32Watch-Maze (MIT),
 * see THIRD_PARTY_NOTICES.md. */

#define MAZE_MAX_SIZE 19
#define MAZE_WALL_TOP    (1U << 0)
#define MAZE_WALL_RIGHT  (1U << 1)
#define MAZE_WALL_BOTTOM (1U << 2)
#define MAZE_WALL_LEFT   (1U << 3)

typedef enum { MAZE_EASY, MAZE_NORMAL, MAZE_HARD, MAZE_LEVELS } maze_level;
typedef struct { float x0, y0, x1, y1; } maze_rect;
typedef struct { float x, y, z; } maze_vec3;

typedef struct {
    int size;                 /* cells per side; the grid is square */
    float board;              /* board side in px (the round screen's width) */
    float cell, wall_half, play_radius;
    uint8_t walls[MAZE_MAX_SIZE][MAZE_MAX_SIZE];
    bool valid[MAZE_MAX_SIZE][MAZE_MAX_SIZE];   /* cell lies inside the round play area */
    int start_row, start_col, goal_row, goal_col, solution_len;
    float ball_x, ball_y, vx, vy, ball_r, hole_r;
    uint32_t rng;
} maze_state;

/* Builds a fresh maze from seed (any value). Returns false only if no
 * connected layout could be made, which the tests rule out for every level. */
bool maze_generate(maze_state *m, maze_level level, float board_px, uint32_t seed);
/* Advance the ball dt seconds under tilt (ax, ay) in g along screen x/y. */
void maze_step(maze_state *m, float ax, float ay, float dt);
bool maze_won(const maze_state *m);
/* Wall rectangles in board px, for drawing; returns how many were written. */
unsigned maze_wall_rects(const maze_state *m, maze_rect *out, unsigned max);
#define MAZE_MAX_WALL_RECTS (2 * MAZE_MAX_SIZE * (MAZE_MAX_SIZE + 1))

/* Tilt relative to the pose at calibration, so the screen can be held at any
 * angle: the two in-screen directions are rebuilt perpendicular to the
 * resting gravity. Readings are in g, screen frame (x right, y down, z into
 * the screen). */
typedef struct { maze_vec3 rest, u, v; float sx, sy; bool ready; } maze_tilt;
bool maze_tilt_calibrate(maze_tilt *t, maze_vec3 rest_gravity);
/* Smoothed tilt in g along screen x/y, with a small dead zone. */
void maze_tilt_apply(maze_tilt *t, maze_vec3 gravity, float *ax, float *ay);
