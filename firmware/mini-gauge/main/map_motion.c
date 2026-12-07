#include "map_motion.h"
#include <math.h>
#include <string.h>
static double longitude_delta(double a,double b)
{
    double d=a-b;if(d>1800000000.)d-=3600000000.;if(d< -1800000000.)d+=3600000000.;return d;
}
bool map_motion_step(map_motion *m,const map_fix *fix,int64_t now,map_pose *out)
{
    if(!m||!fix||!out)return false;
    if(!map_fix_fresh(fix,now)){
        m->evaluated_ms=now;m->pose.valid=false;*out=m->pose;return false;
    }
    int64_t age=map_fix_age_ms(fix,now);
    bool heading=fix->heading_deg!=UINT16_MAX;
    double bearing=fix->version==2?fix->heading_cdeg/100.:fix->heading_deg;
    bool speed=fix->version==2&&fix->speed_cm_s!=UINT16_MAX;
    double velocity=speed?fix->speed_cm_s/100.:0;
    double radians=3.14159265358979323846/180.,latitude=fix->latitude_e7,longitude=fix->longitude_e7;
    double cosine=fmax(.08,cos(latitude/1e7*radians));
    bool new_sample=!m->initialized||fix->received_ms!=m->source.received_ms||fix->sequence!=m->source.sequence||
        fix->latitude_e7!=m->source.latitude_e7||fix->longitude_e7!=m->source.longitude_e7;
    double dt=m->initialized?(now-m->evaluated_ms)/1000.:0;
    double distance=m->initialized?hypot((latitude-m->pose.latitude_e7)*.011132,
        longitude_delta(longitude,m->pose.longitude_e7)*.011132*cosine):0;
    bool reset=!m->initialized||!m->pose.valid||now<m->evaluated_ms||dt>3||
        (new_sample&&distance>fmax(50,velocity*2+(fix->accuracy_cm==UINT16_MAX?0:fix->accuracy_cm/50.)));
    if(speed&&velocity>=.8&&heading){
        double seconds=fmin(age,1200)/1000.;
        latitude+=cos(bearing*radians)*velocity*seconds/.011132;
        longitude+=sin(bearing*radians)*velocity*seconds/(.011132*cosine);
    }
    if(longitude>1800000000.)longitude-=3600000000.;
    if(longitude< -1800000000.)longitude+=3600000000.;
    latitude=fmax(-850000000.,fmin(850000000.,latitude));
    if(reset){
        m->pose=(map_pose){latitude,longitude,bearing,true,heading};m->initialized=true;
    }else if(age<=1200){
        bool stopped=speed&&velocity<.8;
        // Do not make a stopped vehicle wander inside its GPS uncertainty.
        if(!stopped||distance>fmax(3,fix->accuracy_cm/100.)){
            double alpha=stopped?1:1-exp(-fmax(0,dt)/.12);
            m->pose.latitude_e7+=(latitude-m->pose.latitude_e7)*alpha;
            m->pose.longitude_e7+=longitude_delta(longitude,m->pose.longitude_e7)*alpha;
            if(m->pose.longitude_e7>1800000000.)m->pose.longitude_e7-=3600000000.;
            if(m->pose.longitude_e7< -1800000000.)m->pose.longitude_e7+=3600000000.;
        }
        if(heading&&(!stopped||!m->pose.heading_valid)){
            if(!m->pose.heading_valid)m->pose.heading_deg=bearing;
            double delta=fmod(bearing-m->pose.heading_deg+540,360)-180;
            m->pose.heading_deg=fmod(m->pose.heading_deg+delta*(1-exp(-fmax(0,dt)/.12))+360,360);
            m->pose.heading_valid=true;
        }
    }
    m->pose.valid=true;m->source=*fix;m->evaluated_ms=now;*out=m->pose;return true;
}
