#include "map_match.h"
#include <assert.h>
#include <math.h>
#include <stdio.h>
#include <string.h>
#define PI 3.14159265358979323846
static double origin_x,origin_y,meters;
static int tx,ty;
static map_segment geometry[16];
static unsigned count,source_calls;
static void provider(void *roads,map_tile_visitor visit,void *context){(void)roads;source_calls++;visit(tx,ty,4096,geometry,count,context);}
static void road(double ax,double ay,double bx,double by,unsigned flags)
{
    assert(count<16);
    geometry[count++]=(map_segment){
        lround((origin_x+ax/meters-tx)*4096),lround((origin_y-ay/meters-ty)*4096),
        lround((origin_x+bx/meters-tx)*4096),lround((origin_y-by/meters-ty)*4096),2,flags};
}
static map_fix fix_at(int64_t now,uint16_t sequence,double east,double north,unsigned heading,unsigned speed,unsigned accuracy)
{
    double wx=origin_x+east/meters,wy=origin_y-north/meters;
    return (map_fix){.latitude_e7=llround(atan(sinh(PI*(1-2*wy/MAP_VECTOR_WORLD)))*180/PI*1e7),
        .longitude_e7=llround((wx/MAP_VECTOR_WORLD*360-180)*1e7),.heading_deg=heading,.heading_cdeg=heading*100,
        .speed_cm_s=speed,.accuracy_cm=accuracy,.received_ms=now,.version=2,.valid=true,.sequence=sequence};
}
static map_pose raw_pose(map_fix f){return (map_pose){f.latitude_e7,f.longitude_e7,f.heading_cdeg/100.,true,f.heading_cdeg!=UINT16_MAX};}
static void position(map_pose p,double *east,double *north)
{
    double wx,wy;assert(map_vector_world(llround(p.latitude_e7),llround(p.longitude_e7),&wx,&wy));
    *east=map_vector_delta_x(wx,origin_x)*meters;*north=(origin_y-wy)*meters;
}
static bool step(map_match *m,map_position_mode mode,map_fix f,map_pose *out)
{
    map_pose raw=raw_pose(f);return map_match_step(m,mode,&f,&raw,f.received_ms,1,provider,NULL,out);
}
static void lock_two(map_match *m,unsigned heading,unsigned speed,double x,double y,map_pose *out)
{
    assert(!step(m,MAP_POSITION_CAR,fix_at(1000,1,x,y,heading,speed,800),out));
    assert(step(m,MAP_POSITION_CAR,fix_at(1500,2,x,y,heading,speed,800),out));
}
int main(void)
{
    _Static_assert(sizeof(map_segment)==10,"Road metadata must not grow each cached segment");
    assert(sizeof(map_match)<512);
    assert(map_vector_world(350000000,1390000000,&origin_x,&origin_y));
    tx=(int)floor(origin_x);ty=(int)floor(origin_y);meters=40075016.686/MAP_VECTOR_WORLD*cos(35*PI/180);
    map_match m={0};map_pose out;double x,y;
    road(5,-200,5,200,0);lock_two(&m,0,1000,0,0,&out);
    position(out,&x,&y);assert(fabs(x-3.5)<.6&&fabs(y)<.1&&out.heading_deg<1);
    /* Relative left changes with travel direction, never fixed screen-left. */
    m=(map_match){0};lock_two(&m,180,1000,0,0,&out);position(out,&x,&y);assert(fabs(x-6.5)<.6&&fabs(out.heading_deg-180)<1);
    count=0;road(-200,5,200,5,0);m=(map_match){0};lock_two(&m,90,1000,0,0,&out);
    position(out,&x,&y);assert(fabs(y-6.5)<.6&&fabs(out.heading_deg-90)<1);
    /* Stops keep the acquired tangent despite an unreliable opposite course. */
    assert(step(&m,MAP_POSITION_CAR,fix_at(2000,3,0,0,270,0,800),&out));assert(fabs(out.heading_deg-90)<1);
    map_fix f=fix_at(2500,4,0,0,90,1000,800),copy=f;map_pose raw=raw_pose(f);
    assert(map_match_step(&m,MAP_POSITION_CAR,&f,&raw,2500,1,provider,NULL,&out)&&!memcmp(&f,&copy,sizeof f));
    assert(!map_match_step(&m,MAP_POSITION_CAR,&f,&raw,5500,1,provider,NULL,&out)&&!out.valid);
    /* Known one-way carriageways have no additional left offset. */
    count=0;road(-200,5,200,5,MAP_ROAD_ONEWAY);m=(map_match){0};lock_two(&m,90,1000,0,0,&out);
    position(out,&x,&y);assert(fabs(y-5)<.6);
    m=(map_match){0};for(int i=0;i<5;i++)assert(!step(&m,MAP_POSITION_CAR,fix_at(1000+i*500,i+1,0,0,270,1000,800),&out));
    count=0;road(-200,5,200,5,MAP_ROAD_ONEWAY|MAP_ROAD_REVERSE);m=(map_match){0};lock_two(&m,270,1000,0,0,&out);
    position(out,&x,&y);assert(fabs(y-5)<.6&&fabs(out.heading_deg-270)<1);
    /* Equally plausible parallel roads remain raw rather than arbitrary snap. */
    count=0;road(-5,-200,-5,200,0);road(5,-200,5,200,0);m=(map_match){0};
    for(int i=0;i<5;i++)assert(!step(&m,MAP_POSITION_CAR,fix_at(1000+i*500,i+1,0,0,0,1000,800),&out));
    /* Existing confidence resists a jitter-induced jump to the parallel road. */
    count=0;road(0,-200,0,200,0);road(8,-200,8,200,0);m=(map_match){0};lock_two(&m,0,1000,0,0,&out);
    for(int i=0;i<4;i++){assert(step(&m,MAP_POSITION_CAR,fix_at(2000+i*500,i+3,5,10+i*5,0,1000,800),&out));position(out,&x,&y);assert(x<0);}
    /* Perpendicular cross streets lose on heading; far/poor/no map stays GPS. */
    count=0;road(0,-200,0,200,0);road(-200,0,200,0,0);m=(map_match){0};lock_two(&m,0,1000,0,0,&out);assert(out.heading_deg<1);
    assert(!step(&m,MAP_POSITION_CAR,fix_at(2000,3,0,0,0,1000,5000),&out));
    count=0;road(80,-200,80,200,0);m=(map_match){0};
    for(int i=0;i<3;i++)assert(!step(&m,MAP_POSITION_CAR,fix_at(1000+i*500,i+1,0,0,0,1000,800),&out));
    count=0;m=(map_match){0};assert(!step(&m,MAP_POSITION_CAR,fix_at(1000,1,0,0,0,1000,800),&out));
    /* Stationary acquisition cannot invent a tangent. FREE never snaps. */
    road(0,-200,0,200,0);m=(map_match){0};
    for(int i=0;i<4;i++)assert(!step(&m,MAP_POSITION_CAR,fix_at(1000+i*500,i+1,0,0,0,0,800),&out));
    lock_two(&m,0,1000,0,0,&out);
    assert(!step(&m,MAP_POSITION_FREE,fix_at(2000,3,4,0,0,1000,800),&out));position(out,&x,&y);assert(fabs(x-4)<.1);
    /* Same received packet/frame cannot provide the second confidence vote. */
    m=(map_match){0};f=fix_at(1000,1,0,0,0,1000,800);raw=raw_pose(f);
    for(int t=1000;t<3000;t+=50)assert(!map_match_step(&m,MAP_POSITION_CAR,&f,&raw,t,1,provider,NULL,&out));
    assert(step(&m,MAP_POSITION_CAR,fix_at(3000,2,0,0,0,1000,800),&out));
    /* A fix arriving just before the query budget opens is processed later. */
    m=(map_match){0};f=fix_at(1000,1,0,0,0,1000,800);assert(!step(&m,MAP_POSITION_CAR,f,&out));
    f=fix_at(1400,2,0,0,0,1000,800);assert(!step(&m,MAP_POSITION_CAR,f,&out));raw=raw_pose(f);
    assert(map_match_step(&m,MAP_POSITION_CAR,&f,&raw,1500,1,provider,NULL,&out));
    /* Explicitly recognize the opposite tangent only after two fresh votes. */
    assert(step(&m,MAP_POSITION_CAR,fix_at(2000,3,0,0,180,1000,800),&out));assert(out.heading_deg<1);
    assert(step(&m,MAP_POSITION_CAR,fix_at(2500,4,0,0,180,1000,800),&out));assert(out.heading_deg>170);
    /* Automatic is conservative speed intent with hysteresis, not walking ID. */
    m=(map_match){0};
    for(int i=0;i<10;i++)assert(!step(&m,MAP_POSITION_AUTO,fix_at(1000+i*500,i+1,0,i*.5,0,100,800),&out)&&!m.vehicle);
    for(int i=0;i<8;i++)step(&m,MAP_POSITION_AUTO,fix_at(6000+i*500,i+11,0,5+i*3,0,600,800),&out);
    assert(m.vehicle&&m.snapped);
    for(int i=0;i<160;i++)assert(step(&m,MAP_POSITION_AUTO,fix_at(10000+i*500,i+19,0,26,0,0,800),&out)&&m.vehicle);
    for(int i=0;i<25;i++)step(&m,MAP_POSITION_AUTO,fix_at(90000+i*500,i+179,0,26,0,0,800),&out);
    assert(!m.vehicle&&!m.snapped);
    /* Twenty display frames per second do not trigger twenty road scans. */
    m=(map_match){0};map_motion motion={0};unsigned start_calls=source_calls;
    for(int i=0;i<200;i++){
        int t=1000+i*50;if(i%20==0)f=fix_at(t,i/20+1,0,i/20*8,0,800,800);
        map_motion_step(&motion,&f,t,&raw);map_match_step(&m,MAP_POSITION_CAR,&f,&raw,t,1,provider,NULL,&out);
        if(i>=20)assert(m.snapped);
    }
    assert(source_calls-start_calls<=11);
    count=0;road(0,-200,0,200,MAP_LINE_RAIL);m=(map_match){0};
    for(int i=0;i<5;i++)assert(!step(&m,MAP_POSITION_CAR,fix_at(1000+i*500,i+1,0,0,0,1000,800),&out));
    /* BLE carries the matched display pose without rewriting the GPS fix. */
    uint8_t packet[32]={82,MAP_FIX_MATCHED_COMMAND,2,7};
    f=fix_at(1000,1,0,6,90,1000,800);
    memcpy(packet+4,&f.latitude_e7,4);memcpy(packet+8,&f.longitude_e7,4);
    memcpy(packet+12,&f.heading_cdeg,2);memcpy(packet+14,&f.speed_cm_s,2);
    memcpy(packet+16,&f.accuracy_cm,2);memcpy(packet+20,&f.sequence,2);
    map_fix road_fix=fix_at(1000,1,0,1.5,90,1000,800);
    memcpy(packet+22,&road_fix.latitude_e7,4);memcpy(packet+26,&road_fix.longitude_e7,4);
    memcpy(packet+30,&road_fix.heading_cdeg,2);
    map_fix matched={0};
    assert(map_fix_decode_matched(&matched,packet,sizeof packet,1000));
    assert(matched.latitude_e7==f.latitude_e7&&matched.received_ms==1000&&matched.road_matched);
    raw=raw_pose(f);m=(map_match){0};
    assert(map_match_step(&m,MAP_POSITION_CAR,&matched,&raw,1000,1,NULL,NULL,&out));
    position(out,&x,&y);assert(fabs(y-1.5)<.02&&out.heading_deg==90);
    assert(!map_match_step(&m,MAP_POSITION_FREE,&matched,&raw,1050,1,NULL,NULL,&out));
    assert(out.latitude_e7==raw.latitude_e7);
    assert(!map_match_step(&m,MAP_POSITION_CAR,&matched,&raw,4000,1,NULL,NULL,&out)&&!out.valid);
    int32_t distant=road_fix.latitude_e7+5000;memcpy(packet+22,&distant,4);
    assert(!map_fix_decode_matched(&matched,packet,sizeof packet,1000));
    printf("Road matching: left by travel direction, one-way/reverse, stop, ambiguity, hysteresis, stale/quality, rail rejection, raw retention, auto timing and bounded scans passed; state=%zu B, segment=%zu B\n",sizeof(map_match),sizeof(map_segment));
}
