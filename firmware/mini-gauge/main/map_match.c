#include "map_match.h"
#include <math.h>
#include <string.h>

#define PI 3.14159265358979323846
#define WORLD_METERS (40075016.686/MAP_VECTOR_WORLD)
#define QUERY_PERIOD_MS 500

typedef struct {map_match_road road;double x,y,distance,angle,score;bool valid;} choice;
typedef struct {
    double wx,wy,meters,radius,hx,hy;
    const map_match *match;
    choice best,second;
    unsigned examined;
} query;
static double clamp(double x,double lo,double hi){return fmax(lo,fmin(hi,x));}
static double angle_delta(double a,double b){return fmod(a-b+540,360)-180;}
static double direction_angle(double x,double y,double a,double b)
{return acos(clamp(x*a+y*b,-1,1))*180/PI;}
static void project(const map_match_road *r,double wx,double wy,double meters,
                    double *px,double *py,double *distance,double *fraction)
{
    double ax=map_vector_delta_x(r->x1,wx)*meters,ay=(r->y1-wy)*meters;
    double bx=map_vector_delta_x(r->x2,wx)*meters,by=(r->y2-wy)*meters;
    double dx=bx-ax,dy=by-ay,den=dx*dx+dy*dy;
    double t=den>0?-(ax*dx+ay*dy)/den:0;
    *px=ax+clamp(t,0,1)*dx;*py=ay+clamp(t,0,1)*dy;
    *distance=hypot(*px,*py);if(fraction)*fraction=t;
}
static bool connected(const map_match_road *a,const map_match_road *b,double meters)
{
    if(!a->valid||!b->valid)return false;
    double ax[]={a->x1,a->x2},ay[]={a->y1,a->y2};
    double bx[]={b->x1,b->x2},by[]={b->y1,b->y2};
    for(unsigned i=0;i<2;i++)for(unsigned j=0;j<2;j++)
        if(hypot(map_vector_delta_x(ax[i],bx[j]),ay[i]-by[j])*meters<4)return true;
    return false;
}
static bool assess(const map_match_road *r,query *q,choice *out)
{
    double x,y,d;project(r,q->wx,q->wy,q->meters,&x,&y,&d,NULL);
    if(d>q->radius)return false;
    map_match_road road=*r;
    double dot=road.ux*q->hx+road.uy*q->hy;
    if(road.flags&MAP_ROAD_ONEWAY){
        if(road.flags&MAP_ROAD_REVERSE){road.ux=-road.ux;road.uy=-road.uy;}
    }else if(dot<0){road.ux=-road.ux;road.uy=-road.uy;}
    double angle=direction_angle(road.ux,road.uy,q->hx,q->hy);
    if(angle>55)return false;
    double score=d+angle/45*5;
    const map_match *m=q->match;
    if(m->tracked){
        if(road.key==m->road.key)score-=4;
        else if(connected(&road,&m->road,q->meters)&&
                direction_angle(road.ux,road.uy,m->road.ux,m->road.uy)<60)score-=1.5;
    }
    *out=(choice){road,x,y,d,angle,score,true};return true;
}
static bool equivalent(const choice *a,const choice *b)
{
    return a->valid&&b->valid&&hypot(a->x-b->x,a->y-b->y)<.75&&
        direction_angle(a->road.ux,a->road.uy,b->road.ux,b->road.uy)<15;
}
static uint64_t road_key(int tx,int ty,unsigned extent,const map_segment *s)
{
    uint64_t h=UINT64_C(14695981039346656037);
    uint32_t words[]={(uint32_t)tx,(uint32_t)ty,extent,(uint16_t)s->x1,(uint16_t)s->y1,
        (uint16_t)s->x2,(uint16_t)s->y2,s->flags};
    for(unsigned i=0;i<sizeof(words)/sizeof(words[0]);i++){
        h^=words[i];h*=UINT64_C(1099511628211);
    }
    return h;
}
static void visit_roads(int tx,int ty,unsigned extent,const map_segment *segments,size_t count,void *context)
{
    query *q=context;
    if(!extent||!segments||fabs(map_vector_delta_x(tx+.5,q->wx))>2||fabs(ty+.5-q->wy)>2)return;
    float scale=q->meters/extent,ox=map_vector_delta_x(tx,q->wx)*q->meters,oy=(ty-q->wy)*q->meters;
    float radius=q->radius;
    for(size_t i=0;i<count&&q->examined<65536;i++,q->examined++){
        const map_segment *s=&segments[i];if(!map_segment_is_road(s))continue;
        float ax=ox+s->x1*scale,ay=oy+s->y1*scale,bx=ox+s->x2*scale,by=oy+s->y2*scale;
        if(fminf(ax,bx)>radius||fmaxf(ax,bx)<-radius||fminf(ay,by)>radius||fmaxf(ay,by)<-radius)continue;
        double dx=bx-ax,dy=by-ay,length=hypot(dx,dy);if(length<.75)continue;
        map_match_road road={tx+s->x1/(double)extent,ty+s->y1/(double)extent,
            tx+s->x2/(double)extent,ty+s->y2/(double)extent,dx/length,dy/length,
            road_key(tx,ty,extent,s),map_segment_rank(s),s->flags,true};
        choice item;if(!assess(&road,q,&item))continue;
        if(!q->best.valid||item.score<q->best.score){
            if(!equivalent(&item,&q->best))q->second=q->best;
            q->best=item;
        }else if(!equivalent(&item,&q->best)&&(!q->second.valid||item.score<q->second.score))q->second=item;
    }
}
static bool new_sample(const map_match *m,const map_fix *f)
{
    return !m->initialized||f->sequence!=m->last_sample.sequence||
        f->received_ms!=m->last_sample.received_ms||f->latitude_e7!=m->last_sample.latitude_e7||
        f->longitude_e7!=m->last_sample.longitude_e7;
}
static void update_vehicle(map_match *m,map_position_mode mode,const map_fix *f,int64_t now,bool sample)
{
    if(mode==MAP_POSITION_CAR){m->vehicle=true;return;}
    if(mode==MAP_POSITION_FREE){m->vehicle=false;return;}
    if(!sample)return;
    int64_t source=f->received_ms-f->source_age_ms;
    bool speed=f->version==2&&f->speed_cm_s!=UINT16_MAX;
    bool fast=speed&&f->speed_cm_s>=556&&f->heading_cdeg!=UINT16_MAX&&f->accuracy_cm<=1500;
    if(fast){
        if(!m->high_pending||source-m->last_fast_ms>3000||source<m->last_fast_ms){
            m->high_pending=true;m->high_since_ms=source;m->fast_hits=0;
        }
        m->last_fast_ms=source;if(m->fast_hits<8)m->fast_hits++;
        if(m->fast_hits>=3&&source-m->high_since_ms>=3000)m->vehicle=true;
    }else m->high_pending=false;
    if(m->vehicle&&now-m->last_fast_ms>90000)m->vehicle=false;
}
static bool emit_pose(map_match *m,const map_pose *raw,double wx,double wy,double meters,double radius,int64_t now,map_pose *out)
{
    double x,y,d;project(&m->road,wx,wy,meters,&x,&y,&d,NULL);
    if(d>radius)return false;
    /* Small cartographic bias only. Do not shift a known one-way carriageway
     * or an unclassified-direction motorway as if a lane had been measured. */
    double left=(m->road.flags&MAP_ROAD_ONEWAY)||m->road.level==3?0:m->road.level==2?1.5:1.0;
    x+=m->road.uy*left;y-=m->road.ux*left;
    double world_x=wx+x/meters,world_y=wy+y/meters;
    world_x=fmod(world_x+MAP_VECTOR_WORLD,MAP_VECTOR_WORLD);
    out->longitude_e7=(world_x/MAP_VECTOR_WORLD*360-180)*1e7;
    out->latitude_e7=atan(sinh(PI*(1-2*world_y/MAP_VECTOR_WORLD)))*180/PI*1e7;
    double heading=fmod(atan2(m->road.ux,-m->road.uy)*180/PI+360,360);
    double dt=(now-m->evaluated_ms)/1000.;
    if(m->snapped&&dt>0&&dt<3&&m->last_output.heading_valid)
        heading=fmod(m->last_output.heading_deg+angle_delta(heading,m->last_output.heading_deg)*(1-exp(-dt/.12))+360,360);
    out->heading_deg=heading;out->heading_valid=true;out->valid=raw->valid;
    m->correction_m=hypot(x,y);return true;
}
static bool emit_phone_pose(const map_fix *fix,const map_pose *raw,map_pose *out)
{
    if(!fix->road_matched)return false;
    double lat_scale=.011132,lon_scale=lat_scale*cos(fix->road_latitude_e7/1e7*PI/180.);
    double dx=remainder(raw->longitude_e7-fix->longitude_e7,3600000000.)*lon_scale;
    double dy=(raw->latitude_e7-fix->latitude_e7)*lat_scale;
    /* Project the animated position along the matched road, preserving the
     * same look-ahead and left offset as the existing road display. */
    double heading=fix->road_heading_cdeg/100.,angle=heading*PI/180.;
    double east=sin(angle),north=cos(angle);
    double along=clamp(dx*east+dy*north,-22,22);
    out->latitude_e7=clamp(fix->road_latitude_e7+along*north/lat_scale,-850000000.,850000000.);
    out->longitude_e7=remainder(fix->road_longitude_e7+along*east/lon_scale,3600000000.);
    out->heading_deg=heading;out->heading_valid=true;
    return true;
}
bool map_match_step(map_match *m,map_position_mode mode,const map_fix *f,const map_pose *raw,
                    int64_t now,uint32_t revision,map_match_road_source roads,void *roads_context,map_pose *out)
{
    if(!m||!f||!raw||!out)return false;
    *out=*raw;
    if((unsigned)mode>MAP_POSITION_FREE)mode=MAP_POSITION_CAR;
    if(m->initialized&&(m->mode!=mode||now<m->evaluated_ms||now-m->evaluated_ms>3000))memset(m,0,sizeof(*m));
    bool sample=new_sample(m,f);
    update_vehicle(m,mode,f,now,sample);
    bool good=raw->valid&&map_fix_fresh(f,now)&&f->version==2&&f->accuracy_cm<=2500&&
              f->speed_cm_s!=UINT16_MAX;
    if(!map_fix_fresh(f,now))out->valid=false;
    if(!good||!m->vehicle){m->tracked=false;m->pending_hits=0;m->snapped=false;goto done;}
    if(!roads){
        m->tracked=false;m->pending_hits=0;
        m->snapped=emit_phone_pose(f,raw,out);
        goto done;
    }
    double wx,wy;map_vector_world((int32_t)llround(raw->latitude_e7),(int32_t)llround(raw->longitude_e7),&wx,&wy);
    double meters=WORLD_METERS*cos(raw->latitude_e7/1e7*PI/180);
    double radius=clamp(f->accuracy_cm/100.*1.25+2,6,18);
    bool moving=f->speed_cm_s>=150&&f->heading_cdeg!=UINT16_MAX;
    /* A newly connected stationary receiver has no reliable direction. Once
     * acquired, the same road/direction remains usable through a traffic stop. */
    if(!moving){
        if(m->tracked&&emit_pose(m,raw,wx,wy,meters,radius,now,out))m->snapped=true;
        else {m->tracked=false;m->snapped=false;}
        goto done;
    }
    double px,py,d,fraction=0;
    if(m->tracked)project(&m->road,wx,wy,meters,&px,&py,&d,&fraction);
    bool needs=!m->tracked||f->sequence!=m->queried_sequence||revision!=m->revision||fraction<0||fraction>1;
    if(needs&&roads&&(!m->queries||now-m->queried_ms>=QUERY_PERIOD_MS)){
        double heading=f->heading_cdeg/100.*PI/180;
        query q={.wx=wx,.wy=wy,.meters=meters,.radius=radius,.hx=sin(heading),.hy=-cos(heading),.match=m};
        bool query_sample=!m->queries||f->sequence!=m->queried_sequence;
        roads(roads_context,visit_roads,&q);
        m->queries++;m->queried_ms=now;m->queried_sequence=f->sequence;m->revision=revision;
        choice previous={0};
        if(m->tracked){
            /* Stored direction is already travel-oriented; reconstruct original
             * orientation before assess() handles reversed one-way geometry. */
            map_match_road r=m->road;
            double dx=map_vector_delta_x(r.x2,r.x1),dy=r.y2-r.y1,len=hypot(dx,dy);
            if(len>0){r.ux=dx/len;r.uy=dy/len;assess(&r,&q,&previous);}
        }
        bool ambiguous=q.best.valid&&q.second.valid&&q.second.score-q.best.score<3&&
            hypot(q.best.x-q.second.x,q.best.y-q.second.y)>=1;
        choice selected=q.best;
        if(previous.valid&&(ambiguous||!selected.valid||previous.score<=selected.score+2))selected=previous;
        else if(ambiguous)selected.valid=false;
        if(selected.valid){
            bool continuation=m->tracked&&((selected.road.key==m->road.key&&
                direction_angle(selected.road.ux,selected.road.uy,m->road.ux,m->road.uy)<60)||
                (connected(&selected.road,&m->road,meters)&&
                 direction_angle(selected.road.ux,selected.road.uy,m->road.ux,m->road.uy)<60));
            if(continuation){m->road=selected.road;m->pending_hits=0;}
            else if(query_sample){
                bool same=m->pending.valid&&(m->pending.key==selected.road.key||
                    (connected(&m->pending,&selected.road,meters)&&
                     direction_angle(m->pending.ux,m->pending.uy,selected.road.ux,selected.road.uy)<35));
                m->pending_hits=same?m->pending_hits+1:1;m->pending=selected.road;
                if(m->pending_hits>=2){m->road=selected.road;m->tracked=true;m->pending_hits=0;}
                else if(!previous.valid)m->tracked=false;
            }
        }else{m->tracked=false;m->pending_hits=0;m->pending.valid=false;}
    }
    if(m->tracked&&emit_pose(m,raw,wx,wy,meters,radius,now,out))m->snapped=true;
    else {m->tracked=false;m->snapped=false;}
done:
    m->last_sample=*f;m->last_output=*out;m->evaluated_ms=now;m->mode=mode;m->initialized=true;
    return m->snapped;
}
