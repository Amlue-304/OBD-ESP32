#include "map_block_cache.h"
#include "map_theme.h"
#include <stdlib.h>
#include <string.h>
#include <limits.h>
void map_block_init(map_block_cache *c,void *(*allocate)(size_t))
{memset(c,0,sizeof(*c));c->allocate=allocate;c->reserved=-1;}
void map_block_cancel_mosaic(map_block_cache *c){c->composing=false;c->pinned=0;c->output=NULL;c->probe.valid=false;}
void map_block_use_front(map_block_cache *c,const uint16_t *pixels,const map_block_mosaic *f)
{
    if(c->composing)return;
    if(!pixels||!f||!isfinite(f->span)||f->span<=0){
        if(c->fallback.pixels)c->probe.valid=false;
        c->fallback.pixels=NULL;return;
    }
    if(c->fallback.pixels!=pixels||c->fallback.latitude!=f->latitude||c->fallback.longitude!=f->longitude||
       c->fallback.span!=f->span||c->fallback.width!=f->width||c->fallback.theme!=f->theme)c->probe.valid=false;
    c->fallback.pixels=pixels;c->fallback.latitude=f->latitude;c->fallback.longitude=f->longitude;
    c->fallback.span=f->span;c->fallback.width=f->width;c->fallback.theme=f->theme;
}
static bool fallback_available(map_block_cache *c,int32_t lat,int32_t lon,unsigned width,unsigned theme,
                               double scale,int32_t cx,int32_t cy)
{
    if(!c->fallback.pixels||c->fallback.width!=width||c->fallback.theme!=theme)return false;
    double sx,sy,x,y;
    if(!map_vector_world(c->fallback.latitude,c->fallback.longitude,&sx,&sy)||!map_vector_world(lat,lon,&x,&y))return false;
    double source_scale=466/c->fallback.span,ratio=source_scale/scale;
    if(!isfinite(ratio)||ratio<.8||ratio>1.2)return false;
    /* Preserve all of the visible 466px view, with a small motion margin.
     * A base from another region cannot fill missing blocks. */
    if(fabs(map_vector_delta_x(x,sx))*source_scale+241*ratio>320||fabs(y-sy)*source_scale+241*ratio>320)return false;
    c->fallback_step=llround(ratio*65536);
    c->fallback_x=llround((320+map_vector_delta_x(((double)cx-320)/scale,sx)*source_scale)*65536);
    c->fallback_y=llround((320+(((double)cy-320)/scale-sy)*source_scale)*65536);
    c->fallback_background=map_theme_palette(theme)->background;
    return true;
}
void map_block_clear(map_block_cache *c)
{
    for(unsigned i=0;i<MAP_GRID_SLOTS;i++){
        if(c->display_pins&(1u<<i)){
            c->slots[i].valid=false;
            c->retired|=1u<<i;
        }else{
            free(c->slots[i].pixels);
            c->slots[i]=(map_block){0};
        }
    }
    map_block_cancel_mosaic(c);
    c->reserved=-1;c->have_front=c->front_complete=false;
    c->fallback.pixels=NULL;c->revision++;
}
static void set_display_pins(map_block_cache *c,uint32_t pins)
{
    uint32_t retired=c->retired&~pins;
    for(unsigned i=0;i<MAP_GRID_SLOTS;i++){
        if(!(retired&(1u<<i)))continue;
        free(c->slots[i].pixels);
        c->slots[i]=(map_block){0};
    }
    c->retired&=pins;
    c->display_pins=pins;
}
void map_block_release_view(map_block_cache *c){set_display_pins(c,0);}
int map_block_find(const map_block_cache *c,const map_grid_key *key)
{for(unsigned i=0;i<MAP_GRID_SLOTS;i++)if(c->slots[i].valid&&map_grid_equal(&c->slots[i].key,key))return (int)i;return -1;}
static bool camera(const map_grid_key *key,int32_t lat,int32_t lon,uint32_t *n,double *px,double *py,int *gx,int *gy)
{
    double x,y;*n=map_grid_count(key->reference_latitude,key->width);
    if(!*n||!map_vector_world(lat,lon,&x,&y))return false;
    *px=fmod(x*map_grid_scale(*n),(double)*n*256);*py=y*map_grid_scale(*n);*gx=(int)floor(*px/256);*gy=(int)floor(*py/256);return true;
}
static bool profile_equal(const map_grid_key *a,const map_grid_key *b)
{return a->width==b->width&&a->theme==b->theme&&a->reference_latitude==b->reference_latitude&&a->source==b->source;}
int map_block_reserve(map_block_cache *c,const map_grid_key *key,int32_t lat,int32_t lon)
{
    uint32_t n;double px,py;int gx=0,gy=0;
    bool position=camera(key,lat,lon,&n,&px,&py,&gx,&gy);int victim=-1;uint32_t oldest=UINT32_MAX;
    for(unsigned i=0;i<MAP_GRID_SLOTS;i++){
        map_block *b=&c->slots[i];if((c->pinned|c->display_pins)&(1u<<i))continue;
        bool protected=false;
        if(position&&b->valid&&profile_equal(&b->key,key)){
            int dx=abs(b->key.x-gx);if(dx>(int)n/2)dx=n-dx;
            protected=dx<=1&&abs(b->key.y-gy)<=1;
        }
        if(!b->valid){victim=i;break;}
        if(!protected&&b->stamp<oldest){victim=i;oldest=b->stamp;}
    }
    if(victim<0)return -2;
    map_block *b=&c->slots[victim];if(!b->pixels)b->pixels=c->allocate(256*256*2);
    if(!b->pixels)return -1;
    b->valid=false;c->reserved=victim;c->revision++;return victim;
}
void map_block_commit(map_block_cache *c,unsigned slot,const map_grid_key *key,uint32_t crc)
{
    for(unsigned i=0;i<MAP_GRID_SLOTS;i++)if(i!=slot&&c->slots[i].valid&&map_grid_equal(&c->slots[i].key,key))c->slots[i].valid=false;
    map_block *b=&c->slots[slot];b->key=*key;b->crc=crc;b->stamp=++c->clock;b->valid=true;c->reserved=-1;c->revision++;
}
bool map_block_begin(map_block_cache *c,int32_t lat,int32_t lon,unsigned width,unsigned theme,int ax,int ay)
{
    if(c->composing)return true;
    /* A repeated no-work probe is unchanged until the block revision, view
     * or bias changes. Do not sort/search all slots on every UI worker tick. */
    if(c->probe.valid&&c->probe.latitude==lat&&c->probe.longitude==lon&&
       c->probe.width==width&&c->probe.theme==theme&&c->probe.ahead_x==ax&&c->probe.ahead_y==ay&&c->probe.revision==c->revision)return false;
    c->probe.latitude=lat;c->probe.longitude=lon;c->probe.width=width;c->probe.theme=theme;
    c->probe.ahead_x=ax;c->probe.ahead_y=ay;c->probe.revision=c->revision;c->probe.valid=true;
    if(c->have_front&&c->front_revision==c->revision&&c->last_profile.width==width&&c->last_profile.theme==theme){
        uint32_t n;double px,py;int gx,gy;
        if(camera(&c->last_profile,lat,lon,&n,&px,&py,&gx,&gy)){
            double dx=px-c->last_x,world=(double)n*256;if(dx>world/2)dx-=world;if(dx< -world/2)dx+=world;
            int32_t cx=lround(px+ax),cy=lround(py+ay);
            if(cx<gx*256+64)cx=gx*256+64;
            if(cx>gx*256+192)cx=gx*256+192;
            if(cy<gy*256+64)cy=gy*256+64;
            if(cy>gy*256+192)cy=gy*256+192;
            if((fabs(dx)<48&&fabs(py-c->last_y)<48)||(cx==c->last_x&&cy==c->last_y))return false;
        }
    }
    c->lookup_scans++;
    unsigned candidates[MAP_GRID_SLOTS];for(unsigned i=0;i<MAP_GRID_SLOTS;i++)candidates[i]=i;
    for(unsigned i=0;i<MAP_GRID_SLOTS;i++)for(unsigned j=i+1;j<MAP_GRID_SLOTS;j++)if(c->slots[candidates[j]].stamp>c->slots[candidates[i]].stamp){unsigned t=candidates[i];candidates[i]=candidates[j];candidates[j]=t;}
    for(unsigned entry=0;entry<MAP_GRID_SLOTS;entry++){
        const map_block *base=&c->slots[candidates[entry]];if(!base->valid||base->key.width!=width||base->key.theme!=theme)continue;
        bool tried=false;
        for(unsigned previous=0;previous<entry;previous++){
            const map_block *b=&c->slots[candidates[previous]];
            if(b->valid&&profile_equal(&b->key,&base->key)){tried=true;break;}
        }
        if(tried)continue;
        uint32_t n;double px,py;int gx,gy;if(!camera(&base->key,lat,lon,&n,&px,&py,&gx,&gy))continue;
        int32_t cx=lround(px+ax),cy=lround(py+ay);
        if(cx<gx*256+64)cx=gx*256+64;
        if(cx>gx*256+192)cx=gx*256+192;
        if(cy<gy*256+64)cy=gy*256+64;
        if(cy>gy*256+192)cy=gy*256+192;
        bool fallback=fallback_available(c,lat,lon,width,theme,map_grid_scale(n),cx,cy);
        bool complete=true;unsigned tiles=0;uint32_t mask=0,signature=2166136261u;unsigned indices[9];
        for(int dy=-1;dy<=1;dy++)for(int dx=-1;dx<=1;dx++){
            map_grid_key key=base->key;key.x=map_grid_wrap(gx+dx,n);key.y=gy+dy;
            int index=map_block_find(c,&key);unsigned position=(dy+1)*3+dx+1;
            indices[position]=index<0?UINT_MAX:(unsigned)index;
            if(index<0){complete=false;signature*=16777619u;}
            else{tiles++;mask|=1u<<index;signature=(signature^c->slots[index].crc)*16777619u;}
        }
        if(!tiles||(!complete&&!fallback))continue;
        signature^=tiles;
        if(c->have_front&&profile_equal(&base->key,&c->last_profile)&&signature==c->last_signature){
            c->front_revision=c->revision;
            double dx=px-c->last_x,world=(double)n*256;if(dx>world/2)dx-=world;if(dx< -world/2)dx+=world;
            if((fabs(dx)<48&&fabs(py-c->last_y)<48)||(cx==c->last_x&&cy==c->last_y))return false;
        }
        c->probe.valid=false;c->compose_revision=c->revision;
        c->composing=true;c->pinned=mask;c->profile=base->key;c->center_x=cx;c->center_y=cy;c->signature=signature;c->row=0;c->output=NULL;
        c->compose_complete=complete;c->compose_tiles=tiles;
        memcpy(c->indices,indices,sizeof(indices));return true;
    }
    return false;
}
static void finish_mosaic(map_block_cache *c,map_block_mosaic *frame)
{
    uint32_t n=map_grid_count(c->profile.reference_latitude,c->profile.width);
    double scale=map_grid_scale(n),x=c->center_x/scale,y=c->center_y/scale;
    double pi=3.14159265358979323846,lat=atan(sinh(pi*(1-2*y/MAP_VECTOR_WORLD)))*180/pi,lon=x/MAP_VECTOR_WORLD*360-180;
    *frame=(map_block_mosaic){lround(lat*1e7),lround(lon*1e7),466/scale,c->profile.width,c->profile.theme,c->compose_tiles};
    c->front_complete=c->compose_complete;
    c->last_x=c->center_x;c->last_y=c->center_y;c->last_signature=c->signature;
    c->last_profile=c->profile;c->have_front=true;c->front_revision=c->compose_revision;
    map_block_cancel_mosaic(c);
}
bool map_block_take_view(map_block_cache *c,map_grid_view *view,map_block_mosaic *frame)
{
    if(!c->composing||!c->compose_complete||!view||!frame)return false;
    for(unsigned i=0;i<9;i++)view->pixels[i]=c->slots[c->indices[i]].pixels;
    view->x=MAP_CACHE_PIXELS/2-MAP_GRID_PIXELS-c->center_x%MAP_GRID_PIXELS;
    view->y=MAP_CACHE_PIXELS/2-MAP_GRID_PIXELS-c->center_y%MAP_GRID_PIXELS;
    set_display_pins(c,c->pinned);
    finish_mosaic(c,frame);
    return true;
}
bool map_block_step(map_block_cache *c,uint16_t *output,map_block_mosaic *frame)
{
    if(!c->composing||!output||!frame)return false;
    if(!c->compose_complete&&c->fallback.pixels==output){map_block_cancel_mosaic(c);return false;}
    if(c->output&&c->output!=output){map_block_cancel_mosaic(c);return false;}c->output=output;
    int64_t origin_x=(int64_t)c->center_x-320,origin_y=(int64_t)c->center_y-320;
    int gx=(int)floor(c->center_x/256.0),gy=(int)floor(c->center_y/256.0);
    unsigned end=c->row+8;if(end>640)end=640;
    for(;c->row<end;c->row++){
        int64_t yy=origin_y+c->row;int tile_y=(int)floor(yy/256.0),sy=(int)(yy-(int64_t)tile_y*256);
        unsigned x=0;
        while(x<640){int64_t xx=origin_x+x;int tile_x=(int)floor(xx/256.0),sx=(int)(xx-(int64_t)tile_x*256);
            unsigned count=256-sx;if(count>640-x)count=640-x;
            int row=tile_y-gy+1,col=tile_x-gx+1;
            if(row<0||row>2||col<0||col>2){map_block_cancel_mosaic(c);return false;}
            unsigned index=c->indices[row*3+col];uint16_t *target=output+c->row*640+x;
            if(index!=UINT_MAX){map_block *b=&c->slots[index];memcpy(target,b->pixels+sy*256+sx,count*2);}
            else{
                int64_t fy=c->fallback_y+(int64_t)c->row*c->fallback_step+32768;
                int py=fy>=0?fy/65536:(fy-65535)/65536;
                int64_t fx=c->fallback_x+(int64_t)x*c->fallback_step+32768;
                for(unsigned i=0;i<count;i++,fx+=c->fallback_step){
                    int px=fx>=0?fx/65536:(fx-65535)/65536;
                    target[i]=px>=0&&px<640&&py>=0&&py<640?c->fallback.pixels[py*640+px]:c->fallback_background;
                }
            }
            x+=count;
        }
    }
    if(c->row<640)return false;
    finish_mosaic(c,frame);
    return true;
}
