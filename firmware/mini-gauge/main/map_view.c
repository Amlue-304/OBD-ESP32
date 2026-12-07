/* Adapted from MotoNav firmware 1.75 v7.8.11 (predictPose, the "#p" handler
 * and the heading smoothing in drawMapFrame); see third_party/MOTONAV_LICENSE.
 * Changes: WGS84 E7 input/output around a local anchor instead of phone-side
 * metres; prediction age includes the phone's source age and stops when the
 * fix is no longer fresh; turn rate uses sample times rather than receipt. */
#include "map_view.h"
#include <math.h>
#include <string.h>

#define METRES_PER_E7 0.011132
#define REANCHOR_M 20000.f
#define PREDICT_MAX_S 1.5f
#define TURN_HOLD_MS 2500
#define CORRECTION_MS 400.f
#define CORRECTION_MAX_M 60.f
#define CAMERA_TAU_S 0.22f
#define CAMERA_MAX_DPS 70.f
#define CAMERA_MAX_STEP 3.5f
#define PI_F 3.14159265358979323846f

static float wrap180(float a)
{
    a = fmodf(a, 360.f);
    if (a > 180.f) a -= 360.f;
    if (a < -180.f) a += 360.f;
    return a;
}
static float wrap360(float a)
{
    a = fmodf(a, 360.f);
    return a < 0 ? a + 360.f : a;
}
static double longitude_delta(double a, double b)
{
    double d = a - b;
    if (d > 1800000000.) d -= 3600000000.;
    if (d < -1800000000.) d += 3600000000.;
    return d;
}
static void anchor(map_view *v, int32_t latitude, int32_t longitude)
{
    v->anchor_latitude_e7 = latitude;
    v->anchor_longitude_e7 = longitude;
    v->metres_per_e7_x = METRES_PER_E7 * fmax(.08, cos(latitude / 1e7 * 3.14159265358979323846 / 180));
    v->anchored = true;
}
static void local(const map_view *v, int32_t latitude, int32_t longitude, float *x, float *y)
{
    *x = (float)(longitude_delta(longitude, v->anchor_longitude_e7) * v->metres_per_e7_x);
    *y = (float)((latitude - v->anchor_latitude_e7) * METRES_PER_E7);
}
/* MotoNav predictPose: follow the current turn along an arc for tau seconds. */
static void predict(const map_view *v, float tau, float *x, float *y, float *heading)
{
    if (tau < 0) tau = 0;
    if (tau > PREDICT_MAX_S) tau = PREDICT_MAX_S;
    float end = v->heading + v->turn_rate * tau;
    float middle = (v->heading + end) * .5f * PI_F / 180.f;
    *x = v->x + sinf(middle) * v->speed_mps * tau;
    *y = v->y + cosf(middle) * v->speed_mps * tau;
    *heading = end;
}

void map_view_reset(map_view *view)
{
    if (!view) return;
    memset(view, 0, sizeof(*view));
    view->lead_ms = MAP_VIEW_LEAD_DEFAULT_MS;
}
void map_view_set_lead(map_view *view, unsigned lead_ms)
{
    if (view) view->lead_ms = lead_ms > MAP_VIEW_LEAD_MAX_MS ? MAP_VIEW_LEAD_MAX_MS : lead_ms;
}

bool map_view_fix(map_view *v, const map_fix *fix)
{
    if (!v || !fix || !fix->valid || fix->version != 2) return false;
    if (v->have_fix) {
        uint16_t delta = fix->sequence - v->fix.sequence;
        if (fix->received_ms < v->fix.received_ms || delta == 0 || delta >= 32768) return false;
    }
    int64_t sampled = fix->received_ms - fix->source_age_ms;
    bool heading = fix->heading_cdeg < 36000;
    float course = heading ? fix->heading_cdeg / 100.f : v->heading;
    float speed = fix->speed_cm_s == UINT16_MAX ? 0 : fix->speed_cm_s / 100.f;
    if (!v->anchored) anchor(v, fix->latitude_e7, fix->longitude_e7);
    float x, y;
    local(v, fix->latitude_e7, fix->longitude_e7, &x, &y);
    if (fabsf(x) > REANCHOR_M || fabsf(y) > REANCHOR_M) {
        /* Move the anchor without changing any displayed position. */
        float ox, oy;
        map_view old = *v;
        anchor(v, fix->latitude_e7, fix->longitude_e7);
        local(v, (int32_t)lround(old.anchor_latitude_e7), (int32_t)lround(old.anchor_longitude_e7), &ox, &oy);
        v->x += ox; v->y += oy;
        local(v, fix->latitude_e7, fix->longitude_e7, &x, &y);
    }
    /* Turn rate between successive samples; ignore slow, sparse or wild changes. */
    float rate = 0;
    if (v->have_fix && v->have_heading && heading) {
        float dt = (sampled - v->sampled_ms) / 1000.f;
        float change = wrap180(course - v->heading);
        if (dt > .3f && dt < 2.5f && speed * 3.6f >= 6.f && fabsf(change) < 120.f) {
            rate = change / dt;
            if (rate > 45.f) rate = 45.f;
            if (rate < -45.f) rate = -45.f;
        }
    }
    /* The jump between the old prediction and the new sample fades out. */
    if (v->have_fix) {
        float px, py, ph;
        predict(v, (sampled - v->sampled_ms) / 1000.f, &px, &py, &ph);
        float ex = px - x, ey = py - y;
        float remain = v->correction_ms ? fmaxf(0, 1 - (sampled - v->correction_ms) / CORRECTION_MS) : 0;
        ex += v->correction_x * remain;
        ey += v->correction_y * remain;
        if (ex * ex + ey * ey < CORRECTION_MAX_M * CORRECTION_MAX_M) {
            v->correction_x = ex; v->correction_y = ey; v->correction_ms = sampled;
        } else {
            v->correction_x = v->correction_y = 0; v->correction_ms = 0;
        }
    }
    v->x = x; v->y = y;
    v->heading = course;
    v->speed_mps = speed;
    v->sampled_ms = sampled;
    v->turn_rate = v->turn_rate * .3f + rate * .7f;
    v->fix = *fix;
    v->have_fix = true;
    v->have_heading = v->have_heading || heading;
    return true;
}

bool map_view_frame(map_view *v, int64_t now_ms, map_view_pose *out)
{
    if (!out) return false;
    memset(out, 0, sizeof(*out));
    if (!v || !v->have_fix) return false;
    bool fresh = map_fix_fresh(&v->fix, now_ms);
    float x = v->x, y = v->y, heading = v->heading;
    if (fresh) {
        float since = (now_ms - v->sampled_ms) / 1000.f;
        float saved = v->turn_rate;
        if (now_ms - v->sampled_ms > TURN_HOLD_MS) v->turn_rate = 0;
        predict(v, since + v->lead_ms / 1000.f, &x, &y, &heading);
        v->turn_rate = saved;
        if (v->correction_ms) {
            float f = fmaxf(0, 1 - (now_ms - v->correction_ms) / CORRECTION_MS);
            x += v->correction_x * f;
            y += v->correction_y * f;
            if (f == 0) v->correction_ms = 0;
        }
    }
    heading = wrap360(heading);
    if (v->have_heading) {
        if (!v->camera_ready) {
            v->camera_heading = heading;
            v->camera_ready = true;
        } else {
            float dt = v->camera_ms ? (now_ms - v->camera_ms) / 1000.f : .05f;
            if (dt < 0) dt = 0;
            if (dt > .25f) dt = .25f;
            float change = wrap180(heading - v->camera_heading);
            float step = change * (1 - expf(-dt / CAMERA_TAU_S));
            float limit = fminf(CAMERA_MAX_DPS * dt, CAMERA_MAX_STEP);
            if (step > limit) step = limit;
            if (step < -limit) step = -limit;
            v->camera_heading = wrap360(v->camera_heading + step);
        }
        v->camera_ms = now_ms;
    }
    out->latitude_e7 = v->anchor_latitude_e7 + y / METRES_PER_E7;
    out->longitude_e7 = v->anchor_longitude_e7 + x / v->metres_per_e7_x;
    if (out->longitude_e7 > 1800000000.) out->longitude_e7 -= 3600000000.;
    if (out->longitude_e7 < -1800000000.) out->longitude_e7 += 3600000000.;
    if (out->latitude_e7 > 850000000.) out->latitude_e7 = 850000000.;
    if (out->latitude_e7 < -850000000.) out->latitude_e7 = -850000000.;
    out->heading_deg = v->have_heading ? v->camera_heading : 0;
    out->target_heading_deg = heading;
    out->turn_rate_dps = fresh ? v->turn_rate : 0;
    out->valid = true;
    out->heading_valid = v->have_heading;
    out->fresh = fresh;
    return true;
}
