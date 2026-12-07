#include "map_render.h"
#include "map_theme.h"
#include <assert.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
static uint64_t clock_value;
static const map_nav_point *test_route;
static size_t test_route_count;
static unsigned test_theme;
static bool surface_only;
static uint64_t fake_clock(void){clock_value+=100;return clock_value;}
static map_segment lines[MAP_RENDER_LINES];
static map_pointf points[MAP_RENDER_POINTS];
static float crossings[MAP_RENDER_POINTS];
static uint16_t front[MAP_CACHE_PIXELS*MAP_CACHE_PIXELS],back[MAP_CACHE_PIXELS*MAP_CACHE_PIXELS+32],reference[MAP_CACHE_PIXELS*MAP_CACHE_PIXELS];
static map_vertex vertices[]={
 {50,-100},{150,-100},{150,0},{50,0}, {70,-80},{70,-40},{110,-40},{110,-80},
 {-150,50},{-50,50},{-50,150},{-150,150},
 {0,0},{4,0},{4,4},{0,4}, {100,100},{180,100},{180,180},{100,180}};
static uint16_t rings[]={4,4,4,4,4};
static map_polygon polygons[]={
 {.first_vertex=0,.first_ring=0,.ring_count=2,.extent=4096,.kind=MAP_AREA_WATER,.min_x=50,.min_y=-100,.max_x=150,.max_y=0},
 {.first_vertex=8,.first_ring=2,.ring_count=1,.extent=4096,.kind=MAP_AREA_GREEN,.min_x=-150,.min_y=50,.max_x=-50,.max_y=150},
 {.first_vertex=12,.first_ring=3,.ring_count=1,.extent=4096,.kind=MAP_AREA_BUILDING,.min_x=0,.min_y=0,.max_x=4,.max_y=4},
 {.first_vertex=16,.first_ring=4,.ring_count=1,.extent=4096,.kind=MAP_AREA_BUILDING,.min_x=100,.min_y=100,.max_x=180,.max_y=180}};
static map_render_stats run(map_tile_snapshot *source,unsigned width,bool tiny)
{
    for(size_t i=0;i<sizeof(front)/sizeof(*front);i++)front[i]=0x1234;
    for(unsigned i=0;i<16;i++)back[i]=back[MAP_CACHE_PIXELS*MAP_CACHE_PIXELS+16+i]=0x5a5a;
    map_render job;map_render_scene scene={0,0,width,test_theme,true,surface_only};
    assert(map_render_begin(&job,&scene,source,back+16,lines,points,crossings));
    job.route=test_route;job.route_count=test_route_count;unsigned calls=0;
    while(!map_render_step(&job,tiny?300:1000000,fake_clock)){
        assert(++calls<100000);for(unsigned i=0;i<466*466;i+=17)assert(front[i]==0x1234);
    }
    for(unsigned i=0;i<16;i++)assert(back[i]==0x5a5a&&back[MAP_CACHE_PIXELS*MAP_CACHE_PIXELS+16+i]==0x5a5a);
    return job.stats;
}
int main(void)
{
    map_tile_snapshot snapshot={.count=1,.tiles={{.x=8192,.y=8192,.extent=4096,
        .areas={.polygons=polygons,.vertices=vertices,.rings=rings,.polygon_count=4,.vertex_count=20,.ring_count=5}}}};
    unsigned widths[]={150,400,1000};
    for(unsigned i=0;i<3;i++){
        map_render_stats s=run(&snapshot,widths[i],false);memcpy(reference,back+16,sizeof reference);
        assert(s.water==1&&s.green==1&&s.buildings==(i?1:2));
        map_render_stats sliced=run(&snapshot,widths[i],true);
        assert(sliced.slices>1&&!memcmp(reference,back+16,sizeof reference));
        double span=map_scale_span(0,widths[i]);float scale=466/(span*4096);
        int hx=320+90*scale,hy=320-60*scale,wx=320+60*scale,wy=320-90*scale;
        assert(back[16+hy*MAP_CACHE_PIXELS+hx]==map_theme_palette(0)->background);
        assert(back[16+wy*MAP_CACHE_PIXELS+wx]==map_theme_palette(0)->water);
        printf("%um: water=%u green=%u buildings=%u omitted=%u slices=%u\n",widths[i],s.water,s.green,s.buildings,s.building_omitted,sliced.slices);
    }
    /* Bridge has a higher OSM layer; source ordering cannot hide its casing. */
    map_segment roads[]={{0,-200,0,200,2,0},{-200,0,200,0,6,MAP_ROAD_BRIDGE}};
    snapshot.tiles[0].areas=(map_area_mesh){0};snapshot.tiles[0].segments=roads;snapshot.tiles[0].count=2;
    map_render_stats s=run(&snapshot,400,true);assert(s.bridge_lines==1);
    assert(back[16+326*MAP_CACHE_PIXELS+320]==0xffde);memcpy(reference,back+16,sizeof reference);
    map_segment swap=roads[0];roads[0]=roads[1];roads[1]=swap;run(&snapshot,400,true);assert(!memcmp(reference,back+16,sizeof reference));
    assert(map_segment_layer(&roads[0])==1&&map_segment_rank(&roads[0])==2);
    roads[0].flags|=MAP_ROAD_MOTORWAY;
    roads[1].level=3; /* A surface trunk road shares the motorway's importance. */
    surface_only=true;
    s=run(&snapshot,400,true);assert(s.bridge_lines==0);
    assert(back[16+326*MAP_CACHE_PIXELS+320]!=map_theme_palette(0)->background);
    assert(back[16+320*MAP_CACHE_PIXELS+340]==map_theme_palette(0)->background);
    surface_only=false;
    roads[0]=(map_segment){-200,0,200,0,0,MAP_LINE_SUBWAY|MAP_ROAD_TUNNEL};roads[1]=(map_segment){0,-200,0,200,0,MAP_LINE_LIGHT_RAIL};
    s=run(&snapshot,400,true);assert(s.rail_lines==2&&!map_segment_is_road(&roads[0])&&!map_segment_is_road(&roads[1]));
    /* Tracks placed first in source geometry must not consume all road slots. */
    map_segment *dense=calloc(MAP_RENDER_LINES+1,sizeof(*dense));assert(dense);
    for(unsigned i=0;i<MAP_RENDER_LINES;i++)dense[i]=(map_segment){-100,20,100,20,0,MAP_LINE_RAIL};
    dense[MAP_RENDER_LINES]=(map_segment){-100,0,100,0,2,0};
    snapshot.tiles[0].segments=dense;snapshot.tiles[0].count=MAP_RENDER_LINES+1;
    s=run(&snapshot,400,true);assert(s.geometry_limited&&map_segment_is_road(&lines[0]));
    assert(s.rail_lines==MAP_RENDER_LINES-1);free(dense);
    map_nav_point route[]={{0,-5000},{0,5000}};test_route=route;test_route_count=2;
    snapshot.tiles[0].count=0;
    run(&snapshot,400,true);assert(back[16+320*MAP_CACHE_PIXELS+320]==0xdabf);
    memcpy(reference,back+16,sizeof reference);run(&snapshot,400,false);assert(!memcmp(reference,back+16,sizeof reference));
    test_theme=1;run(&snapshot,1000,true);assert(back[16+320*MAP_CACHE_PIXELS+320]==0xff00);
    test_theme=0;route[0].longitude_e7=1799999900;route[1].longitude_e7=-1799999900;
    run(&snapshot,400,true);assert(back[16+320*MAP_CACHE_PIXELS+320]==map_theme_palette(0)->background);
    test_route_count=0;test_route=NULL;
    /* Fixed-grid radar backgrounds must share world-space grid lines across
     * 256px block boundaries, without drawing a false axis in every block. */
    snapshot=(map_tile_snapshot){0};map_render_scene radar={0,0,150,1,true,false};
    for(int block=0;block<2;block++){
        map_render job;assert(map_render_begin(&job,&radar,&snapshot,back+16,lines,points,crossings));
        job.world_grid=true;job.grid_x=1000+block*256;job.grid_y=2000;
        while(!map_render_step(&job,300,fake_clock)){}
        for(int y=192;y<448;y++)for(int x=192;x<448;x++){
            uint16_t expected=(x+job.grid_x)%40==0||(y+job.grid_y)%40==0?0x25a5:map_theme_palette(1)->background;
            assert(back[16+y*640+x]==expected);
        }
    }
    puts("Sliced render: topology/holes, natural retention at all scales, building LOD, immutable front, guard bounds, bridge layer ordering and rail styles passed");
}
