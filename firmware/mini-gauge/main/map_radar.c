#include "map_radar.h"
#include "map_vector.h"
#include "map_scale.h"
#include <math.h>
#include <string.h>
static bool circle_line(double *x,double *y,double *bx,double *by)
{
    const double radius=196;
    double dx=*bx-*x,dy=*by-*y,a=dx*dx+dy*dy;
    if(a<.000001)return false;
    double b=2*(*x*dx+*y*dy),c=(*x)*(*x)+(*y)*(*y)-radius*radius,disc=b*b-4*a*c;
    if(disc<0)return false;
    double lo=fmax(0,(-b-sqrt(disc))/(2*a)),hi=fmin(1,(-b+sqrt(disc))/(2*a));
    if(lo>=hi)return false;
    *bx=*x+hi*dx;*by=*y+hi*dy;*x+=lo*dx;*y+=lo*dy;return true;
}
static bool project(map_nav_point point,double cx,double cy,double scale,double c,double s,double *x,double *y)
{
    double wx,wy;if(!map_vector_world(point.latitude_e7,point.longitude_e7,&wx,&wy))return false;
    double dx=map_vector_delta_x(wx,cx)*scale,dy=(wy-cy)*scale;
    *x=dx*c-dy*s;*y=dx*s+dy*c;return true;
}
void map_radar_build(const map_nav_point *route,size_t count,const map_navigation_info *nav,
    const map_pose *pose,unsigned width,map_radar_view *view)
{
    if(!view)return;
    memset(view,0,sizeof *view);
    if(!route||count<2||!nav||!nav->active||nav->receiving||!pose||!pose->valid||!width)return;
    double cx,cy,span=map_scale_span(lround(pose->latitude_e7),width);
    if(span<=0||!map_vector_world(lround(pose->latitude_e7),lround(pose->longitude_e7),&cx,&cy))return;
    double angle=pose->heading_valid&&isfinite(pose->heading_deg)?-pose->heading_deg*3.14159265358979323846/180:0;
    double c=cos(angle),s=sin(angle),scale=466/span,x,y;
    bool target=project(route[count-1],cx,cy,scale,c,s,&x,&y);
    double distance=target?hypot(x,y):0;
    if(target&&!(nav->flags&MAP_NAV_ARRIVED)&&distance>24){
        view->target_valid=true;view->target_outside=distance>172;
        double gain=distance>172?172/distance:1;
        view->target_x=x*gain;view->target_y=y*gain;
    }
    if(!nav->guidance_fresh||!nav->has_cut||nav->cut_segment>=count-1||
       (nav->flags&(MAP_NAV_PAUSED|MAP_NAV_OFF_ROUTE|MAP_NAV_ARRIVED|MAP_NAV_APPROACH)))return;
    double remaining=fmin(350,width*.45)*466/width;
    for(size_t i=nav->cut_segment;i<count-1&&i<nav->cut_segment+128u&&view->count<MAP_RADAR_LINES&&remaining>0;i++){
        double bx,by;
        if(!project(route[i],cx,cy,scale,c,s,&x,&y)||!project(route[i+1],cx,cy,scale,c,s,&bx,&by))break;
        if(i==nav->cut_segment){double t=fmin(1,nav->cut_fraction/4095.);x+=(bx-x)*t;y+=(by-y)*t;}
        double length=hypot(bx-x,by-y);if(length<.001)continue;
        if(length>remaining){double t=remaining/length;bx=x+(bx-x)*t;by=y+(by-y)*t;}
        remaining-=length;
        if(circle_line(&x,&y,&bx,&by))view->lines[view->count++]=(map_radar_line){x,y,bx,by};
    }
}
