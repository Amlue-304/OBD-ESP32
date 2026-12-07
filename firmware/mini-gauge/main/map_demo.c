#include "map_demo.h"
#include "map_scale.h"
#include <math.h>
#include <string.h>

#define DEMO_EXTENT 4096
#define DEMO_TILE 8192
#define DEMO_POINTS 5
#define DEMO_SPEED_M_S 60
#define DEMO_TURN_SPEED_M_S 10
#define DEMO_SLOW_DISTANCE_M 55
#define DEMO_FINAL_SPEED_M_S 4
#define DEMO_FINAL_DISTANCE_M 10
#define DEMO_ARRIVAL_HOLD_MS 5000
#define DEMO_TILE_REVISION 0xd0000000u

/* Fictional street plan. The route first turns left, right, then left. */
static const map_vertex path[DEMO_POINTS]={{3000,3300},{3000,1600},{1400,1600},{1400,700},{600,700}};
static const uint8_t turns[]={1,2,1,9};
static map_nav_point route[DEMO_POINTS];
static double cumulative[DEMO_POINTS];
static map_segment streets[24];
static map_vertex vertices[64*4];
static map_polygon polygons[64];
static uint16_t rings[64];
static unsigned street_count,area_count,zoom;
static uint32_t revision;
static bool initialized,active,paused;
static int64_t previous_ms,elapsed_ms;
static map_fix fix;
static map_navigation_info guidance;

static map_nav_point coordinate(double x,double y)
{
    const double pi=3.14159265358979323846;
    double world_x=DEMO_TILE+x/DEMO_EXTENT,world_y=DEMO_TILE+y/DEMO_EXTENT;
    return (map_nav_point){
        llround(atan(sinh(pi*(1-2*world_y/MAP_VECTOR_WORLD)))*180/pi*1e7),
        llround((world_x/MAP_VECTOR_WORLD*360-180)*1e7)};
}
static void rectangle(int x1,int y1,int x2,int y2,map_area_kind kind)
{
    if(area_count==64)return;
    unsigned n=area_count++;
    vertices[n*4]=(map_vertex){x1,y1};vertices[n*4+1]=(map_vertex){x2,y1};
    vertices[n*4+2]=(map_vertex){x2,y2};vertices[n*4+3]=(map_vertex){x1,y2};
    rings[n]=4;
    polygons[n]=(map_polygon){.first_vertex=n*4,.first_ring=n,.ring_count=1,.extent=DEMO_EXTENT,
        .kind=kind,.min_x=x1,.min_y=y1,.max_x=x2,.max_y=y2};
}
static void prepare(void)
{
    if(initialized)return;
    const int xs[]={600,1400,3000,3700},ys[]={700,1600,2500,3300};
    for(unsigned i=0;i<4;i++){
        streets[street_count++]=(map_segment){xs[i],0,xs[i],4096,i==2?3:2,0};
        streets[street_count++]=(map_segment){0,ys[i],4096,ys[i],i==1?3:2,0};
    }
    streets[street_count++]=(map_segment){1950,1600,2400,1600,7,MAP_ROAD_BRIDGE};
    streets[street_count++]=(map_segment){3500,0,3500,4096,4,MAP_LINE_RAIL};
    streets[street_count++]=(map_segment){0,2700,4096,2700,0,MAP_LINE_TRAM};
    rectangle(2000,0,2350,4096,MAP_AREA_WATER);
    rectangle(650,2100,1200,3000,MAP_AREA_GREEN);
    for(int x=100;x<3900;x+=800)for(int y=100;y<3900;y+=900){
        if((x<2350&&x+320>2000)||(x<1200&&x+320>650&&y<3000&&y+260>2100))continue;
        rectangle(x,y,x+320,y+260,MAP_AREA_BUILDING);
    }
    double units_m=40075016.686/MAP_VECTOR_WORLD/DEMO_EXTENT;
    for(unsigned i=0;i<DEMO_POINTS;i++){
        route[i]=coordinate(path[i].x,path[i].y);
        if(i)cumulative[i]=cumulative[i-1]+hypot(path[i].x-path[i-1].x,path[i].y-path[i-1].y)*units_m;
    }
    initialized=true;
}
static double drive_duration_s(void)
{
    double seconds=0;
    for (unsigned i=0;i<DEMO_POINTS-1;i++) {
        double length=cumulative[i+1]-cumulative[i];
        double slow=fmin(length,DEMO_SLOW_DISTANCE_M);
        double final=fmin(slow,DEMO_FINAL_DISTANCE_M);
        seconds+=(length-slow)/DEMO_SPEED_M_S+
            (slow-final)/DEMO_TURN_SPEED_M_S+final/DEMO_FINAL_SPEED_M_S;
    }
    return seconds;
}
static double replay_progress(double seconds)
{
    for (unsigned i=0;i<DEMO_POINTS-1;i++) {
        double length=cumulative[i+1]-cumulative[i];
        double slow=fmin(length,DEMO_SLOW_DISTANCE_M);
        double final=fmin(slow,DEMO_FINAL_DISTANCE_M);
        double fast=length-slow;
        if(seconds<fast/DEMO_SPEED_M_S)return cumulative[i]+seconds*DEMO_SPEED_M_S;
        seconds-=fast/DEMO_SPEED_M_S;
        if(seconds<(slow-final)/DEMO_TURN_SPEED_M_S)
            return cumulative[i]+fast+seconds*DEMO_TURN_SPEED_M_S;
        seconds-=(slow-final)/DEMO_TURN_SPEED_M_S;
        if(seconds<final/DEMO_FINAL_SPEED_M_S)
            return cumulative[i]+length-final+seconds*DEMO_FINAL_SPEED_M_S;
        seconds-=final/DEMO_FINAL_SPEED_M_S;
    }
    return cumulative[DEMO_POINTS-1];
}
void map_demo_start(int64_t now)
{
    prepare();
    active=true;paused=false;elapsed_ms=0;previous_ms=now;zoom=0;revision++;
    map_demo_step(now);
}
void map_demo_stop(void){active=paused=false;}
bool map_demo_active(void){return active;}
bool map_demo_paused(void){return paused;}
void map_demo_toggle_pause(void){if(active)paused=!paused;}
unsigned map_demo_width(void){return map_scale_width(zoom);}
void map_demo_zoom(void){zoom++;}
void map_demo_step(int64_t now)
{
    if(!active)return;
    if(!paused&&now>=previous_ms)elapsed_ms+=now-previous_ms;
    previous_ms=now;
    double total=cumulative[DEMO_POINTS-1];
    int64_t drive_ms=llround(drive_duration_s()*1000);
    if(elapsed_ms>=drive_ms+DEMO_ARRIVAL_HOLD_MS){
        elapsed_ms%=drive_ms+DEMO_ARRIVAL_HOLD_MS;
        revision++;
    }
    double progress=elapsed_ms>=drive_ms?total:replay_progress(elapsed_ms/1000.);
    unsigned segment=0;
    while(segment<DEMO_POINTS-2&&progress>=cumulative[segment+1])segment++;
    double fraction=(progress-cumulative[segment])/(cumulative[segment+1]-cumulative[segment]);
    double x=path[segment].x+(path[segment+1].x-path[segment].x)*fraction;
    double y=path[segment].y+(path[segment+1].y-path[segment].y)*fraction;
    map_nav_point point=coordinate(x,y);
    double heading=atan2(path[segment+1].x-path[segment].x,path[segment].y-path[segment+1].y)*180/3.14159265358979323846;
    if(heading<0)heading+=360;
    bool arrived=progress>=total;
    fix=(map_fix){.latitude_e7=point.latitude_e7,.longitude_e7=point.longitude_e7,
        .heading_deg=lround(heading),.received_ms=now,.valid=true,.version=2,.heading_cdeg=lround(heading*100),
        .speed_cm_s=paused||arrived?0:
            (cumulative[segment+1]-progress<=DEMO_FINAL_DISTANCE_M?DEMO_FINAL_SPEED_M_S:
             cumulative[segment+1]-progress<=DEMO_SLOW_DISTANCE_M?DEMO_TURN_SPEED_M_S:DEMO_SPEED_M_S)*100,
        .sequence=fix.sequence+1};
    guidance=(map_navigation_info){.guidance_updates=guidance.guidance_updates+1,.revision=revision,
        .total_m=lround(total),.total_seconds=lround(total/15),
        .remaining_m=lround(total-progress),.remaining_seconds=lround((total-progress)/15),
        .next_m=lround(cumulative[segment+1]-progress),.route_id=revision%65535+1,.point_count=DEMO_POINTS,
        .sequence=fix.sequence,.cut_segment=segment,.cut_fraction=lround(fraction*4095),.maneuver_id=segment+1,
        .turn=arrived?9:turns[segment],.flags=MAP_NAV_ACTIVE|(arrived?MAP_NAV_ARRIVED:0),
        .active=true,.guidance_fresh=true,.has_cut=true,.received_ms=now};
}
bool map_demo_fix(map_fix *out)
{
    if(!active||!out)return false;
    *out=fix;return true;
}
map_navigation_info map_demo_navigation(int64_t now)
{
    map_navigation_info out=guidance;
    out.active=active;out.guidance_fresh=active&&now>=out.received_ms&&now-out.received_ms<1000;
    return out;
}
size_t map_demo_route(map_nav_point *out,size_t capacity,uint32_t *version)
{
    if(version)*version=revision;
    if(!active||!out||capacity<DEMO_POINTS)return 0;
    memcpy(out,route,sizeof route);return DEMO_POINTS;
}
void map_demo_tiles(map_tile_snapshot *out)
{
    *out=(map_tile_snapshot){.count=1,.revision=DEMO_TILE_REVISION,.tiles={{
        .x=DEMO_TILE,.y=DEMO_TILE,.extent=DEMO_EXTENT,.segments=streets,.count=street_count,
        .areas={.polygons=polygons,.vertices=vertices,.rings=rings,.polygon_count=area_count,
            .vertex_count=area_count*4,.ring_count=area_count}}}};
}
