#include "map_heading.h"
#include <math.h>

static float norm(const float a[3])
{
    return sqrtf(a[0]*a[0]+a[1]*a[1]+a[2]*a[2]);
}

bool map_heading_step(map_heading *s, const map_fix *fix, const map_imu_sample *imu,
                      int64_t now, double *degrees)
{
    if(!imu || !map_fix_fresh(fix, now) || fix->version != 2 || fix->speed_cm_s == UINT16_MAX){
        s->anchored = false;
        s->sampled_ms = 0;
        return false;
    }
    float gravity = norm(imu->accel_g), spin = norm(imu->gyro_dps);
    if(!isfinite(gravity) || gravity < .65f || gravity > 1.35f ||
       !isfinite(spin) || spin > 170.f){
        s->sampled_ms = 0;
        return false;
    }
    int64_t elapsed = s->sampled_ms ? now - s->sampled_ms : 0;
    s->sampled_ms = now;
    if(elapsed < 0 || elapsed > 200){
        s->anchored = false;
        elapsed = 0;
    }
    bool stopped = fix->speed_cm_s < 80;
    if(!s->have_up || (stopped && fabsf(gravity-1.f) < .1f && spin < 12.f)){
        float weight = s->have_up ? fminf(.08f, elapsed/1000.f) : 1.f;
        for(unsigned axis=0; axis<3; axis++)
            s->up[axis] += weight*(imu->accel_g[axis]/gravity-s->up[axis]);
        s->have_up = true;
    }
    /* Project onto vertical so mounting tilt does not change the yaw sign.
     * The gyro follows the right-hand rule; GPS bearing increases clockwise. */
    float clockwise = 0;
    for(unsigned axis=0; axis<3; axis++) clockwise -= imu->gyro_dps[axis]*s->up[axis];
    if(fix->speed_cm_s <= 30 && fabsf(gravity-1.f) < .1f && spin < 12.f)
        s->bias_dps += fminf(.05f, elapsed/1600.f)*(clockwise-s->bias_dps);
    float yaw = clockwise-s->bias_dps;
    if(s->anchored && !stopped && now-s->anchor_ms > 2800) s->anchored = false;
    if(s->anchored && !stopped && fabsf(yaw) >= .7f)
        s->degrees += yaw*(elapsed/1000.f);

    bool reliable_course = fix->speed_cm_s >= 200 && fix->accuracy_cm <= 2000 &&
                           fix->heading_cdeg < 36000 && map_fix_age_ms(fix, now) <= 1200;
    bool new_course = !s->anchored || fix->received_ms != s->fix_ms || fix->sequence != s->sequence;
    if(reliable_course && new_course){
        float bearing = fix->heading_cdeg/100.f;
        if(!s->anchored) s->degrees = bearing;
        else if(fabsf(yaw) < 8.f){
            /* A delayed phone course must not pull the displayed heading backwards mid-turn. */
            float difference = remainderf(bearing-s->degrees, 360.f);
            s->degrees += fminf(8.f, fmaxf(-8.f, difference*.22f));
        }
        s->anchored = true;
        s->anchor_ms = now-map_fix_age_ms(fix, now);
        s->fix_ms = fix->received_ms;
        s->sequence = fix->sequence;
    }
    if(!s->anchored) return false;
    s->degrees = fmodf(s->degrees+360.f, 360.f);
    *degrees = fmodf(roundf(s->degrees*2.f)*.5f, 360.f);
    return true;
}
