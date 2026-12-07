#include "map_heading.h"
#include <assert.h>
#include <math.h>
#include <stdio.h>

int main(void)
{
    map_heading heading = {0};
    map_fix fix = {.version=2,.valid=true,.heading_cdeg=35000,.speed_cm_s=0,
                   .accuracy_cm=500,.received_ms=1000,.sequence=1};
    /* A tilted mount with its vertical split between the sensor Y and Z. */
    map_imu_sample imu = {.accel_g={0,.6f,.8f},.gyro_dps={0,-.9f,-1.2f}};
    double degrees;
    for(int64_t now=1000;now<=4000;now+=50){
        fix.received_ms=now;
        assert(!map_heading_step(&heading,&fix,&imu,now,&degrees));
    }
    assert(heading.bias_dps > 1.2f && heading.bias_dps < 1.6f);

    fix.received_ms=4050;fix.sequence++;fix.speed_cm_s=500;
    assert(map_heading_step(&heading,&fix,&imu,4050,&degrees) && degrees==350);
    /* True right turn, with a delayed phone fix during the turn. */
    imu.gyro_dps[1]=-24.9f;imu.gyro_dps[2]=-33.2f;
    for(int64_t now=4100;now<=4550;now+=50){
        if(now==4300){fix.received_ms=now;fix.sequence++;}
        assert(map_heading_step(&heading,&fix,&imu,now,&degrees));
    }
    assert(fabs(degrees-10)<.51);

    imu.gyro_dps[1]=-.9f;imu.gyro_dps[2]=-1.2f;
    fix.received_ms=4600;fix.sequence++;fix.heading_cdeg=1500;
    assert(map_heading_step(&heading,&fix,&imu,4600,&degrees) && degrees>10 && degrees<15);
    double corrected = degrees;
    assert(map_heading_step(&heading,&fix,&imu,4650,&degrees) && degrees==corrected);

    fix.speed_cm_s=0;fix.heading_cdeg=18000;fix.received_ms=4700;fix.sequence++;
    imu.gyro_dps[1]=12;imu.gyro_dps[2]=16;
    assert(map_heading_step(&heading,&fix,&imu,4700,&degrees) && degrees==corrected);
    assert(!map_heading_step(&heading,&fix,NULL,4750,&degrees));
    assert(!map_heading_step(&heading,&fix,&imu,7800,&degrees));

    fix.speed_cm_s=600;fix.heading_cdeg=9000;fix.received_ms=7850;fix.sequence++;
    assert(map_heading_step(&heading,&fix,&imu,7850,&degrees) && degrees==90);
    imu.accel_g[2]=NAN;
    assert(!map_heading_step(&heading,&fix,&imu,7900,&degrees));
    puts("Radar heading: tilted mount, bias, clockwise wrap, delayed course, stationary hold and sensor/GPS fallback passed");
    return 0;
}
