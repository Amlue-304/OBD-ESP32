#include "map_radar.h"
#include <assert.h>
#include <math.h>
#include <stdio.h>
int main(void)
{
    map_nav_point route[]={{0,0},{0,9000},{9000,9000},{9000,900000}};
    map_navigation_info nav={.active=true,.guidance_fresh=true,.has_cut=true,.cut_fraction=2048};
    map_pose pose={.valid=true,.heading_valid=true,.heading_deg=90,.longitude_e7=4500};
    map_radar_view view;
    map_radar_build(route,4,&nav,&pose,150,&view);
    assert(view.target_valid&&view.target_outside&&view.count>0&&view.count<=2);
    assert(hypot(view.target_x,view.target_y)<=172.01);
    double length=0;
    for(unsigned i=0;i<view.count;i++){
        map_radar_line l=view.lines[i];
        assert(hypot(l.x1,l.y1)<=196.01&&hypot(l.x2,l.y2)<=196.01);
        length+=hypot(l.x2-l.x1,l.y2-l.y1);
    }
    assert(length<=209.71); /* At most 67.5 m ahead at the 150 m width. */
    assert(fabs(view.lines[0].x1)<.1&&fabs(view.lines[0].y1)<.1);
    assert(fabs(view.lines[0].x2)<.1&&view.lines[0].y2< -140); /* East is up. */
    map_radar_build(route,4,&nav,&pose,1000,&view);length=0;
    for(unsigned i=0;i<view.count;i++){map_radar_line l=view.lines[i];length+=hypot(l.x2-l.x1,l.y2-l.y1);}
    assert(view.count>0&&length<=350*466/1000.+.01);
    unsigned flags[]={MAP_NAV_PAUSED,MAP_NAV_OFF_ROUTE,MAP_NAV_APPROACH,MAP_NAV_ARRIVED};
    for(unsigned i=0;i<4;i++){
        nav.flags=flags[i];map_radar_build(route,4,&nav,&pose,400,&view);assert(!view.count);
        if(flags[i]==MAP_NAV_ARRIVED)assert(!view.target_valid);
    }
    nav.flags=0;nav.guidance_fresh=false;map_radar_build(route,4,&nav,&pose,400,&view);assert(!view.count&&view.target_valid);
    nav.guidance_fresh=true;nav.has_cut=false;map_radar_build(route,4,&nav,&pose,1000,&view);assert(!view.count);
    nav.has_cut=true;nav.cut_segment=UINT16_MAX;map_radar_build(route,4,&nav,&pose,150,&view);assert(!view.count);
    pose.valid=false;map_radar_build(route,4,&nav,&pose,150,&view);assert(!view.count&&!view.target_valid);
    /* Dateline proximity must not put a nearby destination a world away. */
    map_nav_point seam[]={{0,1799999000},{0,-1799999000}};
    pose=(map_pose){.valid=true,.longitude_e7=1799999000,.heading_valid=true,.heading_deg=90};
    nav=(map_navigation_info){.active=true,.guidance_fresh=true,.has_cut=true};
    map_radar_build(seam,2,&nav,&pose,150,&view);assert(view.count==1&&!view.target_outside);
    assert(view.lines[0].y2< -60&&view.lines[0].y2> -80);
    route[3].latitude_e7=INT32_MAX;map_radar_build(route,4,&nav,&pose,150,&view);assert(!view.target_valid);
    puts("Radar geometry: local forward cut, 350m cap, circle bounds, heading-up, stale/arrival flags and dateline passed");
}
