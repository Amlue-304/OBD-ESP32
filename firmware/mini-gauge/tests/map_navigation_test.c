#include "map_navigation.h"
#include <assert.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
static uint8_t *load(const char *path,size_t *n){FILE*f=fopen(path,"rb");assert(f);fseek(f,0,SEEK_END);*n=ftell(f);rewind(f);uint8_t*p=malloc(*n);assert(p&&fread(p,1,*n,f)==*n);fclose(f);return p;}
int main(int argc,char **argv)
{
    assert(map_navigation_init());map_navigation_reset();size_t n;
    const char *dir=getenv("NAV_TEST_OUTPUT");char fixture[512];
    snprintf(fixture,sizeof fixture,"%s/cross-language.bin",dir?dir:"build/host/navigation");
    uint8_t *frames=load(fixture,&n);assert(n==220);
    for(size_t i=0;i<80;i+=20)assert(map_navigation_receive(frames+i,20,100));
    map_navigation_info s=map_navigation_status(100);assert(!s.active&&s.receiving&&!s.surface_only);
    uint8_t bad[20];memcpy(bad,frames+80,20);bad[2]++;
    assert(!map_navigation_receive(bad,20,100));assert(!map_navigation_status(100).active);
    assert(map_navigation_receive(frames+80,20,100));s=map_navigation_status(100);
    assert(s.active&&s.surface_only&&s.route_id==42&&s.point_count==4&&s.total_m==333);
    map_nav_point points[MAP_NAV_POINTS];uint32_t revision;
    assert(map_navigation_copy(points,MAP_NAV_POINTS,&revision)==4&&points[0].latitude_e7==350000000&&points[3].longitude_e7==1390010000);
    assert(map_navigation_receive(frames+100,20,100));s=map_navigation_status(100);
    assert(s.guidance_updates==1&&s.guidance_fresh&&s.turn==2&&s.next_m==99&&s.remaining_m==333);
    assert(!map_navigation_status(8100).guidance_fresh);
    assert(map_navigation_receive(frames+100,20,8101));assert(!map_navigation_status(8101).guidance_fresh&&map_navigation_status(8101).guidance_updates==1);
    memcpy(bad,frames+100,20);bad[4]=bad[5]=0;assert(map_navigation_receive(bad,20,8200));assert(map_navigation_status(8200).guidance_fresh&&map_navigation_status(8200).guidance_updates==2);
    bad[4]=255;bad[5]=255;assert(!map_navigation_receive(bad,20,8300));
    assert(map_navigation_receive(frames+120,20,8301));s=map_navigation_status(8301);
    assert(s.has_cut&&s.cut_segment==0&&s.cut_fraction==2048&&s.next_m==72&&s.remaining_m==140&&s.remaining_seconds==44);
    memcpy(bad,frames+120,20);bad[4]=2;bad[15]=1; /* 16th segment is out of bounds. */
    assert(!map_navigation_receive(bad,20,8302));
    memcpy(bad,frames+120,20);bad[4]=2;bad[11]=0x10;
    assert(map_navigation_receive(bad,20,8303));assert(map_navigation_status(8303).cut_fraction==2048);
    assert(map_navigation_receive(frames+140,20,8304));s=map_navigation_status(8304);
    assert(s.flags==(MAP_NAV_ACTIVE|MAP_NAV_PAUSED|MAP_NAV_APPROACH)&&s.next_m==82);
    memcpy(bad,frames+140,20);bad[4]=4;bad[6]&=~MAP_NAV_PAUSED;
    assert(!map_navigation_receive(bad,20,8305));
    assert(map_navigation_receive(frames+160,20,8306));s=map_navigation_status(8306);
    assert(s.maneuver_id==4095&&s.has_cut&&s.cut_segment==0&&s.cut_fraction==2048&&s.remaining_seconds==44&&s.flags==MAP_NAV_ACTIVE);
    assert(!map_navigation_status(16306).guidance_fresh);
    assert(map_navigation_receive(frames+160,20,16307)&&!map_navigation_status(16307).guidance_fresh);
    assert(map_navigation_receive(frames+180,20,16308));s=map_navigation_status(16308);
    assert(s.maneuver_id==1&&s.turn==7&&s.next_m==100&&s.remaining_seconds==604800&&s.flags==MAP_NAV_ACTIVE);
    assert(map_navigation_receive(frames+200,20,16309));s=map_navigation_status(16309);
    assert(s.maneuver_id==2&&s.next_m==82&&s.flags==(MAP_NAV_ACTIVE|MAP_NAV_PAUSED|MAP_NAV_APPROACH));
    memcpy(bad,frames+160,20);bad[4]=7;bad[18]&=15;bad[19]=0;
    assert(!map_navigation_receive(bad,20,16310)); /* Zero maneuver token. */
    memcpy(bad,frames+160,20);bad[4]=7;bad[6]|=64;
    assert(!map_navigation_receive(bad,20,16310));
    memcpy(bad,frames+160,20);bad[4]=7;bad[6]|=MAP_NAV_APPROACH|MAP_NAV_PAUSED;
    assert(!map_navigation_receive(bad,20,16310)); /* Approach cannot carry a cut. */
    uint8_t probe[20]={MAP_NAV_MAGIC,0,4};assert(map_navigation_receive(probe,20,16310));
    probe[2]=5;assert(!map_navigation_receive(probe,20,16310));
    /* Partial replacement, out-of-order data and checksum failure preserve front. */
    memcpy(bad,frames+20,20);bad[2]=43;bad[14]^=1;assert(map_navigation_receive(bad,20,8400));
    memcpy(bad,frames+40,20);bad[4]=bad[5]=bad[6]=255;bad[7]=127;
    assert(!map_navigation_receive(bad,20,8400));
    assert(!map_navigation_receive(frames+60,20,8400));
    assert(map_navigation_receive(frames+40,20,8400));assert(map_navigation_receive(frames+60,20,8400));
    memcpy(bad,frames+80,20);bad[2]=43;assert(!map_navigation_receive(bad,20,8400));
    assert(map_navigation_copy(points,MAP_NAV_POINTS,&revision)==4&&map_navigation_status(8400).route_id==42);
    /* Bound checks and route-specific cancellation. */
    memcpy(bad,frames+20,20);bad[4]=1;bad[5]=8;assert(!map_navigation_receive(bad,20,8500));
    memset(bad,0,20);bad[0]=MAP_NAV_MAGIC;bad[1]=5;bad[2]=44;assert(!map_navigation_receive(bad,20,8500));
    bad[2]=0;assert(map_navigation_receive(bad,20,8500));s=map_navigation_status(8500);assert(!s.active&&!s.surface_only);
    assert(!map_navigation_receive(bad,19,8500));bad[0]=2;assert(!map_navigation_receive(bad,20,8500));
    free(frames);
    if(argc>1){
        uint8_t *real=load(argv[1],&n);assert(n%20==0);
        for(size_t i=0;i<n;i+=20)assert(map_navigation_receive(real+i,20,10000+i));
        s=map_navigation_status(10000+n);assert(s.active&&!s.surface_only&&s.route_id==43&&s.point_count>=2);
        printf("Public Swift-to-C route: %u points, %u meters, committed atomically\n",s.point_count,s.total_m);free(real);
    }
    map_navigation_reset();assert(!map_navigation_status(20000).active);
    puts("Navigation receiver: cross-language wire/checksum, ordered pairs, atomic replacement, bounds, guidance TTL/duplicates/wrap, clear and disconnect passed");
}
