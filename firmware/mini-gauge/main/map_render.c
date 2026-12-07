#include "map_render.h"
#include "map_theme.h"
#include "map_tokyo.h"
#include <math.h>
#include <string.h>
#include <limits.h>
enum {CLEAR,AREAS,PROJECT,LINES,ROUTE,DONE};
static unsigned outcode(float x,float y){return (x< -48?1:x>MAP_CACHE_PIXELS+48?2:0)|(y< -48?4:y>MAP_CACHE_PIXELS+48?8:0);}
static bool clip(float *x1,float *y1,float *x2,float *y2)
{
    for(unsigned n=0;n<8;n++){
        unsigned a=outcode(*x1,*y1),b=outcode(*x2,*y2);if(!(a|b))return true;if(a&b)return false;
        unsigned c=a?a:b;float x,y;
        if(c&12){y=c&4?-48:MAP_CACHE_PIXELS+48;if(*y1==*y2)return false;x=*x1+(*x2-*x1)*(y-*y1)/(*y2-*y1);}
        else{x=c&1?-48:MAP_CACHE_PIXELS+48;if(*x1==*x2)return false;y=*y1+(*y2-*y1)*(x-*x1)/(*x2-*x1);}
        if(c==a){*x1=x;*y1=y;}else{*x2=x;*y2=y;}
    }
    return false;
}
static unsigned road_width(unsigned rank,unsigned meters)
{
    unsigned pixels=lroundf((rank==3?14:rank==2?8:4)*466.f/meters);
    unsigned lo=rank==3?4:rank==2?3:2,hi=rank==3?48:rank==2?30:16;
    return pixels<lo?lo:pixels>hi?hi:pixels;
}
static int line_layer(const map_segment *s)
{
    int key=map_segment_layer(s)*2+((s->flags&MAP_ROAD_BRIDGE)?1:0);
    if((s->flags&MAP_ROAD_TUNNEL)&&key>=0)key=-1;
    return key;
}
/* ESP32-S3 uses software double division. Cache the unchanged tile origin
 * and layer grid scale instead of recomputing them for every feature/pass. */
static map_render_transform *transform(map_render *j,unsigned extent)
{
    map_render_transform *t=&j->transforms[j->tile];
    if(t->extent!=extent){
        t->extent=extent;t->scale=466.0/(j->span*extent);j->stats.transform_updates++;
    }
    return t;
}
static void add_line(map_render *j,float x1,float y1,float x2,float y2,uint8_t level,uint8_t flags)
{
    if(!clip(&x1,&y1,&x2,&y2))return;
    if(j->line_count==MAP_RENDER_LINES){j->stats.geometry_limited=true;return;}
    map_segment s={lroundf(x1),lroundf(y1),lroundf(x2),lroundf(y2),level,flags};
    j->lines[j->line_count++]=s;int layer=line_layer(&s);
    unsigned bit=layer+64;j->occupied_layers[bit/32]|=UINT32_C(1)<<(bit%32);
    if(layer<j->min_layer)j->min_layer=layer;
    if(layer>j->max_layer)j->max_layer=layer;
}
static void dashed(map_render *j,const map_segment *s,unsigned width,uint16_t color)
{
    float dx=s->x2-s->x1,dy=s->y2-s->y1,len=hypotf(dx,dy);if(len<.1f)return;
    for(float at=0;at<len;at+=11){float end=fminf(at+6,len);
        map_raster_line(j->pixels,MAP_CACHE_PIXELS,MAP_CACHE_PIXELS,lroundf(s->x1+dx*at/len),lroundf(s->y1+dy*at/len),
            lroundf(s->x1+dx*end/len),lroundf(s->y1+dy*end/len),width,color);
    }
}
static void rail(map_render *j,const map_segment *s)
{
    const map_palette *p=map_theme_palette(j->scene.theme);unsigned kind=s->flags&MAP_LINE_KIND_MASK;
    uint16_t color=p->rail;
    if(kind==MAP_LINE_LIGHT_RAIL||kind==MAP_LINE_TRAM)color=p->light_rail;
    unsigned width=j->scene.width_m>=1000?1:2;
    if(s->flags&MAP_ROAD_BRIDGE)map_raster_line(j->pixels,MAP_CACHE_PIXELS,MAP_CACHE_PIXELS,s->x1,s->y1,s->x2,s->y2,width+2,p->rail_bridge);
    if(kind==MAP_LINE_SUBWAY||(s->flags&MAP_ROAD_TUNNEL)){dashed(j,s,width,p->tunnel);return;}
    map_raster_line(j->pixels,MAP_CACHE_PIXELS,MAP_CACHE_PIXELS,s->x1,s->y1,s->x2,s->y2,width,color);
    float dx=s->x2-s->x1,dy=s->y2-s->y1,len=hypotf(dx,dy);
    if(len<1)return;
    for(float at=6;at<len;at+=j->scene.width_m>=1000?20:13){
        float x=s->x1+dx*at/len,y=s->y1+dy*at/len,nx=-dy/len*2.5f,ny=dx/len*2.5f;
        map_raster_line(j->pixels,MAP_CACHE_PIXELS,MAP_CACHE_PIXELS,lroundf(x-nx),lroundf(y-ny),lroundf(x+nx),lroundf(y+ny),1,color);
    }
}
static void finish_polygon(map_render *j)
{
    if(j->kind==MAP_AREA_WATER)j->stats.water++;
    else if(j->kind==MAP_AREA_GREEN)j->stats.green++;
    else j->stats.buildings++;
    j->poly_phase=0;j->poly=NULL;
}
static void polygon_unit(map_render *j)
{
    const map_palette *p=map_theme_palette(j->scene.theme);
    uint16_t color=j->kind==MAP_AREA_WATER?p->water:j->kind==MAP_AREA_GREEN?p->green:p->building;
    if(j->poly_phase==1){
        size_t end=j->projected_points+128;if(end>j->poly_points)end=j->poly_points;
        for(;j->projected_points<end;j->projected_points++){
            map_vertex v=j->mesh->vertices[j->poly->first_vertex+j->projected_points];
            j->points[j->projected_points]=(map_pointf){j->ox+v.x*j->scale,j->oy+v.y*j->scale};
        }
        if(end==j->poly_points){
            if(!map_raster_polygon_begin(&j->fill,MAP_CACHE_PIXELS,MAP_CACHE_PIXELS,j->points,j->poly_points,j->rings,j->poly->ring_count))finish_polygon(j);
            else j->poly_phase=2;
        }
    }else if(j->poly_phase==2){
        if(map_raster_polygon_step(&j->fill,j->pixels,MAP_CACHE_PIXELS,MAP_CACHE_PIXELS,j->crossings,color,1)){
            if(j->kind==MAP_AREA_BUILDING&&j->scene.width_m<=150){j->poly_phase=3;j->outline_ring=j->outline_edge=j->outline_offset=0;}
            else finish_polygon(j);
        }
    }else{
        if(j->outline_ring>=j->poly->ring_count){finish_polygon(j);return;}
        unsigned n=j->rings[j->outline_ring];
        map_pointf a=j->points[j->outline_offset+j->outline_edge],b=j->points[j->outline_offset+(j->outline_edge+1)%n];
        if(clip(&a.x,&a.y,&b.x,&b.y))map_raster_line(j->pixels,MAP_CACHE_PIXELS,MAP_CACHE_PIXELS,lroundf(a.x),lroundf(a.y),lroundf(b.x),lroundf(b.y),1,p->building_outline);
        if(++j->outline_edge==n){j->outline_offset+=n;j->outline_ring++;j->outline_edge=0;}
    }
}
static void areas_unit(map_render *j)
{
    unsigned cap=j->scene.width_m<=150?4096:j->scene.width_m<=400?2048:768;
    if(j->kind==MAP_AREA_BUILDING&&j->stats.buildings>=cap){j->phase=PROJECT;j->tile=j->index=0;return;}
    for(unsigned checked=0;checked<32;checked++){
        if(j->tile==j->source->count){
            j->tile=j->index=0;
            if(j->kind==MAP_AREA_GREEN)j->kind=MAP_AREA_WATER;
            else if(j->kind==MAP_AREA_WATER){j->kind=MAP_AREA_BUILDING;j->zone=0;}
            else if(++j->zone==3)j->phase=PROJECT;
            return;
        }
        const map_tile_view *tile=&j->source->tiles[j->tile];const map_area_mesh *mesh=&tile->areas;
        if(j->index==mesh->polygon_count){j->tile++;j->index=0;continue;}
        const map_polygon *poly=&mesh->polygons[j->index++];if(poly->kind!=j->kind||!poly->extent)continue;
        if(!j->transforms[j->tile].areas_near)continue;
        map_render_transform *t=transform(j,poly->extent);
        float scale=t->scale,ox=t->ox,oy=t->oy;
        float left=ox+poly->min_x*scale,right=ox+poly->max_x*scale,top=oy+poly->min_y*scale,bottom=oy+poly->max_y*scale;
        if(right<0||left>MAP_CACHE_PIXELS-1||bottom<0||top>MAP_CACHE_PIXELS-1)continue;
        if(j->kind==MAP_AREA_BUILDING){
            float dx=(left+right)/2-MAP_CACHE_PIXELS/2,dy=(top+bottom)/2-MAP_CACHE_PIXELS/2,d=dx*dx+dy*dy;
            unsigned zone=d<160*160?0:d<320*320?1:2;if(zone!=j->zone)continue;
            float size=j->scene.width_m<=150?1.5f:j->scene.width_m<=400?2.5f:4.f;
            float area=j->scene.width_m<=150?0:j->scene.width_m<=400?24:64;
            if(right-left<size||bottom-top<size||(right-left)*(bottom-top)<area){j->stats.building_omitted++;continue;}
        }
        if(poly->first_ring+poly->ring_count>mesh->ring_count){j->stats.geometry_limited=true;continue;}
        size_t n=0;for(unsigned r=0;r<poly->ring_count;r++)n+=mesh->rings[poly->first_ring+r];
        if(n>MAP_RENDER_POINTS||poly->first_vertex+n>mesh->vertex_count){j->stats.geometry_limited=true;continue;}
        j->mesh=mesh;j->poly=poly;j->rings=mesh->rings+poly->first_ring;j->poly_points=n;
        j->projected_points=0;j->ox=ox;j->oy=oy;j->scale=scale;j->poly_phase=1;return;
    }
}
static void project_unit(map_render *j)
{
    if(!j->scene.has_fix){
        if(j->tile==sizeof(tokyo_roads)/sizeof(tokyo_roads[0])){j->phase=LINES;j->index=0;j->layer_key=j->min_layer;return;}
        const map_road *r=&tokyo_roads[j->tile];
        if(j->index+1>=r->count){j->tile++;j->index=0;return;}
        map_sample_point a=r->points[j->index],b=r->points[++j->index];
        add_line(j,MAP_CACHE_PIXELS/2+a.x-233,MAP_CACHE_PIXELS/2+a.y-233,MAP_CACHE_PIXELS/2+b.x-233,MAP_CACHE_PIXELS/2+b.y-233,r->level,0);return;
    }
    for(unsigned n=0;n<64;n++){
        if(j->tile==j->source->count){
            if(!j->project_pass){j->project_pass=1;j->tile=j->index=0;return;}
            j->phase=LINES;j->index=0;j->layer_key=j->min_layer;return;
        }
        const map_tile_view *tile=&j->source->tiles[j->tile];
        if(j->index==tile->count){j->tile++;j->index=0;continue;}
        const map_segment *s=&tile->segments[j->index++];
        bool road=map_segment_is_road(s);
        if((!road&&!(s->flags&MAP_LINE_KIND_MASK))||road!=(j->project_pass==0))continue;
        if(!tile->extent)continue;
        if(j->scene.surface_only&&(s->flags&MAP_ROAD_MOTORWAY))continue;
        map_render_transform *t=transform(j,tile->extent);
        float scale=t->scale,ox=t->ox,oy=t->oy;
        add_line(j,ox+s->x1*scale,oy+s->y1*scale,ox+s->x2*scale,oy+s->y2*scale,s->level,s->flags);
    }
}
static void lines_unit(map_render *j)
{
    if(!j->line_count||j->layer_key>j->max_layer){j->phase=ROUTE;j->index=0;return;}
    for(unsigned checked=0;checked<64;checked++){
        if(j->index==j->line_count){
            j->index=0;
            if(++j->pass==5){
                j->pass=0;
                do{j->layer_key++;}while(j->layer_key<=j->max_layer&&
                    !(j->occupied_layers[(j->layer_key+64)/32]&(UINT32_C(1)<<((j->layer_key+64)%32))));
            }
            return;
        }
        const map_segment *s=&j->lines[j->index++];if(line_layer(s)!=j->layer_key)continue;
        bool car=map_segment_is_road(s);unsigned rank=map_segment_rank(s);
        if(j->pass==4){
            if(car)continue;
            rail(j,s);j->stats.rail_lines++;if(s->flags&MAP_ROAD_BRIDGE)j->stats.bridge_lines++;return;
        }
        if(!car||(j->pass&&rank!=j->pass))continue;
        const map_palette *p=map_theme_palette(j->scene.theme);
        unsigned width=road_width(rank,j->scene.has_fix?j->scene.width_m:400);
        uint16_t color=j->pass?(rank>=2?p->road:p->minor):p->casing;
        if(!j->pass){
            if(s->flags&MAP_ROAD_TUNNEL)continue;
            width+=s->flags&MAP_ROAD_BRIDGE?6:j->scene.width_m<=150?4:2;
            if(s->flags&MAP_ROAD_BRIDGE)color=p->bridge;
        }
        if(s->flags&MAP_ROAD_TUNNEL)dashed(j,s,width,color);
        else map_raster_line(j->pixels,MAP_CACHE_PIXELS,MAP_CACHE_PIXELS,s->x1,s->y1,s->x2,s->y2,width,color);
        if(j->pass&&(s->flags&MAP_ROAD_BRIDGE))j->stats.bridge_lines++;
        return;
    }
}
static void route_unit(map_render *j)
{
    if(!j->scene.has_fix||!j->route||j->index+1>=j->route_count){j->phase=DONE;j->done=true;j->active=false;return;}
    const map_nav_point *a=&j->route[j->index],*b=&j->route[++j->index];double ax,ay,bx,by;
    if(!map_vector_world(a->latitude_e7,a->longitude_e7,&ax,&ay)||!map_vector_world(b->latitude_e7,b->longitude_e7,&bx,&by))return;
    float x1=MAP_CACHE_PIXELS/2+map_vector_delta_x(ax,j->cx)*466/j->span,y1=MAP_CACHE_PIXELS/2+(ay-j->cy)*466/j->span;
    float x2=x1+map_vector_delta_x(bx,ax)*466/j->span,y2=MAP_CACHE_PIXELS/2+(by-j->cy)*466/j->span;
    if(!clip(&x1,&y1,&x2,&y2))return;
    unsigned width=j->scene.width_m<=150?9:j->scene.width_m<=400?7:5;
    const map_palette *palette=map_theme_palette(j->scene.theme);
    uint16_t color=palette->route,edge=palette->route_outline;
    map_raster_line(j->pixels,MAP_CACHE_PIXELS,MAP_CACHE_PIXELS,lroundf(x1),lroundf(y1),lroundf(x2),lroundf(y2),width+4,edge);
    map_raster_line(j->pixels,MAP_CACHE_PIXELS,MAP_CACHE_PIXELS,lroundf(x1),lroundf(y1),lroundf(x2),lroundf(y2),width,color);
    if(j->index+1==j->route_count&&x2>=0&&x2<MAP_CACHE_PIXELS&&y2>=0&&y2<MAP_CACHE_PIXELS){
        /* Draw an arrival ring only at the real end, never a clipped edge. */
        float ex=MAP_CACHE_PIXELS/2+map_vector_delta_x(bx,j->cx)*466/j->span,ey=MAP_CACHE_PIXELS/2+(by-j->cy)*466/j->span;
        if(fabsf(ex-x2)<.5f&&fabsf(ey-y2)<.5f){
            map_raster_line(j->pixels,MAP_CACHE_PIXELS,MAP_CACHE_PIXELS,lroundf(x2),lroundf(y2),lroundf(x2),lroundf(y2),17,edge);
            map_raster_line(j->pixels,MAP_CACHE_PIXELS,MAP_CACHE_PIXELS,lroundf(x2),lroundf(y2),lroundf(x2),lroundf(y2),11,color);
        }
    }
}
bool map_render_begin(map_render *j,const map_render_scene *scene,const map_tile_snapshot *source,
                      uint16_t *pixels,map_segment *lines,map_pointf *points,float *crossings)
{
    if(!j||!scene||!source||!pixels||!lines||!points||!crossings||!scene->width_m||source->count>4)return false;
    *j=(map_render){.scene=*scene,.source=source,.pixels=pixels,.lines=lines,.points=points,.crossings=crossings,
        .active=true,.kind=MAP_AREA_GREEN,.min_layer=INT_MAX,.max_layer=INT_MIN};
    j->span=scene->has_fix?map_scale_span(scene->latitude_e7,scene->width_m):.5;
    if(!j->span||!map_vector_world(scene->latitude_e7,scene->longitude_e7,&j->cx,&j->cy)){j->active=false;return false;}
    for(unsigned i=0;i<source->count;i++){
        const map_tile_view *tile=&source->tiles[i];map_render_transform *t=&j->transforms[i];
        t->ox=MAP_CACHE_PIXELS/2+map_vector_delta_x(tile->x,j->cx)*466/j->span;
        t->oy=MAP_CACHE_PIXELS/2+(tile->y-j->cy)*466/j->span;
        t->areas_near=fabs(map_vector_delta_x(tile->x+.5,j->cx))<=2&&fabs(tile->y+.5-j->cy)<=2;
    }
    return true;
}
bool map_render_step(map_render *j,unsigned budget_us,uint64_t (*clock_us)(void))
{
    if(!j||j->done||!j->active)return true;
    uint64_t start=clock_us?clock_us():0,elapsed=0;unsigned units=0;
    do{
        unsigned stage=j->poly_phase?AREAS:j->phase;uint64_t previous_elapsed=elapsed;
        if(j->poly_phase)polygon_unit(j);
        else if(j->phase==CLEAR){
            const map_palette *p=map_theme_palette(j->scene.theme);
            unsigned end=j->row+8;if(end>MAP_CACHE_PIXELS)end=MAP_CACHE_PIXELS;
            for(;j->row<end;j->row++)for(unsigned x=0;x<MAP_CACHE_PIXELS;x++){
                uint16_t color=p->background;
                if(j->scene.theme==1){
                    int64_t gx=(int64_t)x+(j->world_grid?j->grid_x:0),gy=(int64_t)j->row+(j->world_grid?j->grid_y:0);
                    if(gx%40==0||gy%40==0)color=!j->world_grid&&(x==MAP_CACHE_PIXELS/2||j->row==MAP_CACHE_PIXELS/2)?0x1383:0x25a5;
                }
                j->pixels[j->row*MAP_CACHE_PIXELS+x]=color;
            }
            if(j->row==MAP_CACHE_PIXELS)j->phase=j->scene.has_fix?AREAS:PROJECT;
        }else if(j->phase==AREAS)areas_unit(j);
        else if(j->phase==PROJECT)project_unit(j);
        else if(j->phase==LINES)lines_unit(j);
        else if(j->phase==ROUTE)route_unit(j);
        else {j->done=true;j->active=false;}
        j->stats.steps++;units++;if(clock_us)elapsed=clock_us()-start;
        if(stage<=ROUTE)j->stats.stage_us[stage]+=elapsed-previous_elapsed;
    }while(j->active&&units<4096&&(!clock_us||elapsed<budget_us));
    j->stats.slices++;j->stats.cpu_us+=elapsed;if(elapsed>j->stats.max_slice_us)j->stats.max_slice_us=elapsed;
    return j->done;
}
