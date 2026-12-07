#include "map_vector.h"
#include "map_raster.h"
#include <assert.h>
#include <stdio.h>
#include <stdlib.h>
#include <inttypes.h>
#include "map_area_fixture.h"
int main(int argc,char **argv)
{
    map_area_mesh mesh={.polygon_capacity=12288,.vertex_capacity=65536,.ring_capacity=16384};
    mesh.polygons=malloc(mesh.polygon_capacity*sizeof(*mesh.polygons));
    mesh.vertices=malloc(mesh.vertex_capacity*sizeof(*mesh.vertices));mesh.rings=malloc(mesh.ring_capacity*sizeof(*mesh.rings));
    map_vertex *scratch=malloc(4096*sizeof(*scratch));assert(mesh.polygons&&mesh.vertices&&mesh.rings&&scratch);
    assert(map_vector_decode_areas(area_fixture,sizeof(area_fixture),&mesh,scratch,4096)==MAP_VECTOR_OK);
    assert(mesh.polygon_count==4&&mesh.ring_count==5&&mesh.vertex_count==20);
    assert(mesh.polygons[0].kind==MAP_AREA_WATER&&mesh.polygons[0].ring_count==2);
    assert(mesh.polygons[1].kind==MAP_AREA_GREEN&&mesh.polygons[2].kind==MAP_AREA_BUILDING&&mesh.polygons[3].kind==MAP_AREA_BUILDING);
    uint16_t pixels[100*100];map_pointf points[20];float crossing[20];
    for(unsigned i=0;i<8;i++)points[i]=(map_pointf){mesh.vertices[i].x,mesh.vertices[i].y};
    map_raster_clear(pixels,100,100,0x1234);map_raster_polygon(pixels,100,100,points,8,mesh.rings,2,crossing,0xffff);
    assert(pixels[10*100+10]==0xffff&&pixels[50*100+50]==0x1234&&pixels[90*100+90]==0xffff);
    mesh.polygon_capacity=2;
    assert(map_vector_decode_areas(area_fixture,sizeof(area_fixture),&mesh,scratch,4096)==MAP_VECTOR_LIMIT);
    assert(mesh.polygon_count==2&&mesh.polygons[0].kind==MAP_AREA_WATER&&mesh.polygons[1].kind==MAP_AREA_GREEN&&!mesh.natural_limited);
    mesh.polygon_capacity=12288;
    mesh.vertex_capacity=7;
    assert(map_vector_decode_areas(area_fixture,sizeof(area_fixture),&mesh,scratch,4096)==MAP_VECTOR_LIMIT);
    /* Outer+hole water polygon never survives as a partially filled lake. */
    for(size_t i=0;i<mesh.polygon_count;i++)assert(mesh.polygons[i].kind!=MAP_AREA_WATER);
    mesh.vertex_capacity=65536;
    for(size_t n=1;n<sizeof(area_fixture);n++){
        map_vector_result result=map_vector_decode_areas(area_fixture,n,&mesh,scratch,4096);
        if(result==MAP_VECTOR_INVALID)assert(!mesh.polygon_count&&!mesh.vertex_count&&!mesh.ring_count);
        assert(mesh.polygon_count<=4&&mesh.vertex_count<=20&&mesh.ring_count<=5);
    }
    if(argc>1){
        FILE *f=fopen(argv[1],"rb");assert(f);fseek(f,0,SEEK_END);long n=ftell(f);rewind(f);
        uint8_t *data=malloc(n);assert(data&&fread(data,1,n,f)==(size_t)n);fclose(f);
        map_vector_result result=map_vector_decode_areas(data,n,&mesh,scratch,4096);assert(result==MAP_VECTOR_OK);
        size_t kinds[4]={0};uint64_t hash=UINT64_C(14695981039346656037);
        for(size_t i=0;i<mesh.polygon_count;i++){
            map_polygon p=mesh.polygons[i];kinds[p.kind]++;hash^=p.kind;hash*=UINT64_C(1099511628211);
            size_t offset=p.first_vertex;
            for(unsigned j=0;j<p.ring_count;j++){
                uint16_t count=mesh.rings[p.first_ring+j];
                for(unsigned k=0;k<2;k++){hash^=(count>>(8*k))&255;hash*=UINT64_C(1099511628211);}
                for(unsigned j2=0;j2<count;j2++){
                    map_vertex v=mesh.vertices[offset++];uint16_t values[]={v.x,v.y};
                    for(unsigned a=0;a<2;a++)for(unsigned b=0;b<2;b++){hash^=(values[a]>>(8*b))&255;hash*=UINT64_C(1099511628211);}
                }
            }
        }
        printf("areas=%zu rings=%zu vertices=%zu water=%zu green=%zu building=%zu hash=%" PRIu64 "\n",mesh.polygon_count,mesh.ring_count,mesh.vertex_count,kinds[1],kinds[2],kinds[3],hash);free(data);
    }
    free(mesh.polygons);free(mesh.vertices);free(mesh.rings);free(scratch);
    puts("map areas: independent polygon/hole fixture, multipolygons, filtering, atomic limits and truncation passed");
}
