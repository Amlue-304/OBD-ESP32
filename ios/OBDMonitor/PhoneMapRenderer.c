#include "PhoneMapRenderer.h"
#include "map_render.h"
#include "map_match.h"
#include "map_theme.h"
#include "map_grid.h"
#include <stdlib.h>
#include <string.h>
#include <time.h>
#include <zlib.h>
typedef struct {map_render_scene scene;map_tile_snapshot tiles;bool tile,preview;bool borrowed[4];double cx,cy,span;} phone_scene;
uint32_t mini_phone_crc32(const uint8_t *data,size_t length)
{return (uint32_t)crc32(0,data,(uInt)length);}
uint16_t mini_phone_style_color(unsigned theme,unsigned role)
{
    const map_palette *p=map_theme_palette(theme);
    const uint16_t values[]={p->background,p->casing,p->road,p->minor,p->water,p->green,p->building,p->building_outline,p->route,p->route_outline,p->marker,p->outline};
    return role<sizeof values/sizeof *values?values[role]:0;
}
uint32_t mini_phone_grid_count(int32_t latitude,unsigned width){return map_grid_count(latitude,width);}
void *mini_phone_tile_create(int32_t x,int32_t y,int32_t ref,unsigned width,unsigned theme)
{
    uint32_t n=map_grid_count(ref,width);
    if(!n||x<0||y<0||x>=(int32_t)n||y>=(int32_t)n||theme>=MAP_THEME_COUNT)return NULL;
    double cx=(x+.5)*MAP_VECTOR_WORLD/n,cy=(y+.5)*MAP_VECTOR_WORLD/n;
    double lon=cx/MAP_VECTOR_WORLD*360-180,lat=atan(sinh(3.14159265358979323846*(1-2*cy/MAP_VECTOR_WORLD)))*180/3.14159265358979323846;
    if(lat< -85||lat>85)return NULL;
    phone_scene *s=mini_phone_scene_create(lround(lat*1e7),lround(lon*1e7),width,theme);
    if(s){s->tile=true;s->cx=cx;s->cy=cy;s->span=466.0/map_grid_scale(n);}return s;
}
void *mini_phone_preview_create(int32_t lat,int32_t lon,unsigned width,unsigned theme)
{phone_scene *s=mini_phone_scene_create(lat,lon,width,theme);if(s)s->preview=true;return s;}
void *mini_phone_scene_create(int32_t lat,int32_t lon,unsigned width,unsigned theme)
{
    if((width!=150&&width!=400&&width!=1000)||theme>=MAP_THEME_COUNT||lat< -850000000||lat>850000000||lon< -1800000000||lon>1800000000)return NULL;
    phone_scene *s=calloc(1,sizeof(*s));if(s)s->scene=(map_render_scene){lat,lon,width,theme,true,false};return s;
}
void mini_phone_scene_surface_only(void *scene){((phone_scene *)scene)->scene.surface_only=true;}
void mini_phone_scene_destroy(void *scene)
{
    phone_scene *s=scene;if(!s)return;
    for(unsigned i=0;i<s->tiles.count;i++){
        if(s->borrowed[i])continue;
        map_tile_view *t=&s->tiles.tiles[i];free((void *)t->segments);free(t->areas.polygons);free(t->areas.vertices);free(t->areas.rings);
    }
    free(s);
}
void *mini_phone_geometry_create(int x,int y,const uint8_t *data,size_t length)
{
    if(!data||!length)return NULL;
    map_segment *segments=malloc(65536*sizeof(*segments));
    map_vertex *scratch=malloc(8192*sizeof(*scratch));
    map_area_mesh mesh={.polygon_capacity=32768,.vertex_capacity=262144,.ring_capacity=65535};
    mesh.polygons=malloc(mesh.polygon_capacity*sizeof(*mesh.polygons));mesh.vertices=malloc(mesh.vertex_capacity*sizeof(*mesh.vertices));mesh.rings=malloc(mesh.ring_capacity*sizeof(*mesh.rings));
    size_t count=0;unsigned extent=0;
    bool ok=segments&&scratch&&mesh.polygons&&mesh.vertices&&mesh.rings&&
        map_vector_decode(data,length,segments,65536,&count,&extent)!=MAP_VECTOR_INVALID&&
        map_vector_decode_areas(data,length,&mesh,scratch,8192)!=MAP_VECTOR_INVALID;
    free(scratch);
    if(!ok){free(segments);free(mesh.polygons);free(mesh.vertices);free(mesh.rings);return NULL;}
    map_tile_view *tile=malloc(sizeof(*tile));
    if(!tile){free(segments);free(mesh.polygons);free(mesh.vertices);free(mesh.rings);return NULL;}
    *tile=(map_tile_view){.x=x,.y=y,.extent=extent,.segments=segments,.count=count,.areas=mesh};return tile;
}
void mini_phone_geometry_destroy(void *geometry)
{map_tile_view *t=geometry;if(!t)return;free((void *)t->segments);free(t->areas.polygons);free(t->areas.vertices);free(t->areas.rings);free(t);}
bool mini_phone_scene_borrow(void *scene,void *geometry)
{phone_scene *s=scene;map_tile_view *t=geometry;if(!s||!t||s->tiles.count>=4)return false;s->borrowed[s->tiles.count]=true;s->tiles.tiles[s->tiles.count++]=*t;return true;}
bool mini_phone_scene_add(void *scene,int x,int y,const uint8_t *data,size_t length)
{
    phone_scene *s=scene;if(!s||s->tiles.count>=4)return false;
    map_tile_view *t=mini_phone_geometry_create(x,y,data,length);if(!t)return false;
    s->tiles.tiles[s->tiles.count++]=*t;free(t);return true;
}
static uint64_t clock_us(void){struct timespec t;clock_gettime(CLOCK_MONOTONIC,&t);return (uint64_t)t.tv_sec*1000000+t.tv_nsec/1000;}
static bool validate_image(const uint8_t *data,size_t length,unsigned side)
{
    size_t expected=(size_t)side*side*2,header=0;unsigned colors=0;
    if(length>=4&&data[0]=='I'&&data[1]=='P'&&data[2]==1){colors=(unsigned)data[3]+1;header=4+colors*2;expected/=2;if(length<=header)return false;}
    uint8_t *out=malloc(expected+1);if(!out)return false;
    z_stream z={0};z.next_in=(Bytef *)data+header;z.avail_in=(uInt)(length-header);z.next_out=out;z.avail_out=(uInt)expected+1;
    bool ok=false;
    if(inflateInit(&z)==Z_OK){ok=inflate(&z,Z_FINISH)==Z_STREAM_END&&z.total_in==length-header&&z.total_out==expected;inflateEnd(&z);}
    if(ok&&colors)for(size_t i=0;i<expected;i++)if(out[i]>=colors){ok=false;break;}
    free(out);return ok;
}
bool mini_phone_image_validate(const uint8_t *data,size_t length){return validate_image(data,length,MAP_CACHE_PIXELS);}
bool mini_phone_tile_validate(const uint8_t *data,size_t length){return validate_image(data,length,MAP_GRID_PIXELS);}
bool mini_phone_scene_encode(void *scene,uint8_t *output,size_t capacity,size_t *length,uint32_t *crc)
{
    phone_scene *s=scene;if(!s||!s->tiles.count||!output||!length||!crc)return false;
    uint16_t *pixels=malloc(MAP_CACHE_PIXELS*MAP_CACHE_PIXELS*2);
    map_segment *lines=malloc(MAP_RENDER_LINES*sizeof(*lines));
    map_pointf *points=malloc(MAP_RENDER_POINTS*sizeof(*points));float *crossings=malloc(MAP_RENDER_POINTS*sizeof(*crossings));
    map_render *job=malloc(sizeof(*job));bool ok=false;
    if(!pixels||!lines||!points||!crossings||!job)goto done;
    if(!map_render_begin(job,&s->scene,&s->tiles,pixels,lines,points,crossings))goto done;
    if(s->tile){
        job->cx=s->cx;job->cy=s->cy;job->span=s->span;
        job->world_grid=true;job->grid_x=lround(s->cx*466/s->span)-320;job->grid_y=lround(s->cy*466/s->span)-320;
        for(unsigned i=0;i<s->tiles.count;i++){
            const map_tile_view *t=&s->tiles.tiles[i];
            job->transforms[i].ox=320+map_vector_delta_x(t->x,job->cx)*466/job->span;
            job->transforms[i].oy=320+(t->y-job->cy)*466/job->span;
            job->transforms[i].extent=0;
        }
    }
    uint64_t started=clock_us();
    while(!map_render_step(job,6000,clock_us))if(clock_us()-started>3000000)goto done;
    /* Flat-colour map styles. Index before deflate so BLE does not
     * send two bytes per pixel or any per-location full-frame duplicates. */
    size_t count=MAP_CACHE_PIXELS*MAP_CACHE_PIXELS;
    if(s->preview){
        for(unsigned y=0;y<MAP_GRID_PIXELS;y++)for(unsigned x=0;x<MAP_GRID_PIXELS;x++)pixels[y*MAP_GRID_PIXELS+x]=pixels[(y*MAP_CACHE_PIXELS/MAP_GRID_PIXELS)*MAP_CACHE_PIXELS+x*MAP_CACHE_PIXELS/MAP_GRID_PIXELS];
        count=MAP_GRID_PIXELS*MAP_GRID_PIXELS;
    }else if(s->tile){
        for(unsigned y=0;y<MAP_GRID_PIXELS;y++)memmove(pixels+y*MAP_GRID_PIXELS,pixels+(y+192)*MAP_CACHE_PIXELS+192,MAP_GRID_PIXELS*2);
        count=MAP_GRID_PIXELS*MAP_GRID_PIXELS;
    }
    unsigned colors=0;uint16_t palette[256];
    int16_t *lookup=malloc(65536*sizeof(*lookup));uint8_t *indices=malloc(count);
    if(lookup&&indices){
        for(unsigned i=0;i<65536;i++)lookup[i]=-1;
        for(size_t i=0;i<count;i++){
            unsigned color=pixels[i];int index=lookup[color];
            if(index<0){if(colors==256){colors=0;break;}index=colors;palette[colors++]=color;lookup[color]=index;}
            indices[i]=(uint8_t)index;
        }
    }
    size_t header=colors?4+colors*2:0;
    if(capacity>header){
        if(colors){output[0]='I';output[1]='P';output[2]=1;output[3]=colors-1;for(unsigned i=0;i<colors;i++){output[4+i*2]=palette[i];output[5+i*2]=palette[i]>>8;}}
        uLongf bytes=capacity-header;
        if(compress2(output+header,&bytes,colors?indices:(Bytef *)pixels,colors?count:count*2,3)==Z_OK){
            *length=bytes+header;*crc=(uint32_t)crc32(0,output,(uInt)*length);ok=true;
        }
    }
    free(lookup);free(indices);
done:free(pixels);free(lines);free(points);free(crossings);free(job);return ok;
}

void *mini_phone_matcher_create(void){return calloc(1,sizeof(map_match));}
void mini_phone_matcher_destroy(void *matcher){free(matcher);}

typedef struct { void *const *tiles; size_t count; } phone_match_tiles;
static void visit_phone_match_tiles(void *roads,map_tile_visitor visitor,void *context)
{
    const phone_match_tiles *source=roads;
    for(size_t i=0;i<source->count;i++){
        const map_tile_view *tile=source->tiles[i];
        if(tile)visitor(tile->x,tile->y,tile->extent,tile->segments,tile->count,context);
    }
}
bool mini_phone_match_location(void *matcher,const uint8_t *data,size_t length,int64_t now,
    uint32_t revision,void *const *tiles,size_t count,uint8_t *pose)
{
    map_fix fix;
    if(!matcher||!pose||!tiles||!count||count>4||
       !map_fix_decode(&fix,data,length,now)||!fix.valid||fix.version!=2)return false;
    map_pose raw={fix.latitude_e7,fix.longitude_e7,fix.heading_cdeg/100.,true,fix.heading_cdeg!=UINT16_MAX};
    map_pose matched;
    phone_match_tiles source={tiles,count};
    if(!map_match_step(matcher,MAP_POSITION_CAR,&fix,&raw,now,revision,visit_phone_match_tiles,&source,&matched))
        return false;
    uint32_t lat=(uint32_t)(int32_t)llround(matched.latitude_e7);
    uint32_t lon=(uint32_t)(int32_t)llround(matched.longitude_e7);
    unsigned heading=(unsigned)lround(matched.heading_deg*100)%36000;
    for(unsigned i=0;i<4;i++){
        pose[i]=(uint8_t)(lat>>(i*8));pose[i+4]=(uint8_t)(lon>>(i*8));
    }
    pose[8]=(uint8_t)heading;pose[9]=(uint8_t)(heading>>8);
    return true;
}
