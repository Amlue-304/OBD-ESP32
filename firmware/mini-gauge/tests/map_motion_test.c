#include "map_motion.h"
#include <assert.h>
#include <math.h>
#include <stdio.h>
#include <string.h>
int main(void)
{
    map_motion m={0};map_pose p;
    map_fix f={.latitude_e7=350000000,.longitude_e7=1390000000,.heading_deg=90,
        .received_ms=1000,.valid=true,.version=2,.heading_cdeg=9000,.speed_cm_s=1667,.accuracy_cm=500,.sequence=1};
    assert(map_motion_step(&m,&f,1000,&p));double first=p.longitude_e7;
    for(int t=1050;t<=2200;t+=50)assert(map_motion_step(&m,&f,t,&p));
    assert(p.longitude_e7>first);double last=p.longitude_e7;
    assert(map_motion_step(&m,&f,2500,&p)&&p.longitude_e7==last);
    assert(map_motion_step(&m,&f,3999,&p)&&p.longitude_e7==last);
    assert(!map_motion_step(&m,&f,4000,&p)&&p.longitude_e7==last&&!p.valid);
    f.sequence++;f.received_ms=4100;f.longitude_e7=1391000000;
    assert(map_motion_step(&m,&f,4100,&p)&&p.longitude_e7==f.longitude_e7);
    f.sequence++;f.received_ms=4200;f.speed_cm_s=0;
    map_motion_step(&m,&f,4200,&p);last=p.longitude_e7;
    f.sequence++;f.received_ms=4300;f.longitude_e7+=20;
    map_motion_step(&m,&f,4300,&p);assert(p.longitude_e7==last);
    m=(map_motion){0};f.speed_cm_s=1000;f.heading_deg=359;f.heading_cdeg=35900;f.received_ms=5000;
    map_motion_step(&m,&f,5000,&p);f.sequence++;f.heading_deg=1;f.heading_cdeg=100;f.received_ms=5050;
    map_motion_step(&m,&f,5050,&p);assert(p.heading_deg>358||p.heading_deg<2);
    f.valid=false;last=p.longitude_e7;assert(!map_motion_step(&m,&f,5100,&p)&&p.longitude_e7==last);
    f.valid=true;f.received_ms=5200;f.source_age_ms=3000;
    assert(!map_motion_step(&m,&f,5200,&p));
    // Stationary source never moves, including absent speed/course metadata.
    m=(map_motion){0};f.source_age_ms=0;f.speed_cm_s=0;f.received_ms=6000;
    map_motion_step(&m,&f,6000,&p);last=p.longitude_e7;
    for(int t=6050;t<9000;t+=50){map_motion_step(&m,&f,t,&p);assert(p.longitude_e7==last);}
    puts("map motion: bounded prediction, stop, stale/invalid hold, jump reset and heading wrap passed");
}
