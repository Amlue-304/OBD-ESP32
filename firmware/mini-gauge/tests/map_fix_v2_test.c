#include "map_fix.h"
#include <assert.h>
#include <stdio.h>
#include <string.h>
static void put16(uint8_t *p,unsigned n){p[0]=n;p[1]=n>>8;}
int main(void)
{
    uint8_t b[20]={2,7};map_fix f={0},latest={0};
    put16(b+10,35900);put16(b+12,1667);put16(b+14,800);put16(b+16,500);put16(b+18,65535);
    assert(map_fix_decode(&f,b,20,1000)&&f.heading_deg==359&&f.speed_cm_s==1667);
    assert(map_fix_fresh(&f,3499)&&!map_fix_fresh(&f,3500));assert(!map_fix_fresh(&f,999));
    assert(map_fix_accept(&latest,&f));f.received_ms=2000;
    assert(!map_fix_accept(&latest,&f)&&latest.received_ms==1000); // heartbeat is not new GPS
    f.sequence=65534;assert(!map_fix_accept(&latest,&f));
    f.sequence=0;assert(map_fix_accept(&latest,&f)); // wrap is a newer sample
    f.valid=false;assert(map_fix_accept(&latest,&f)&&!map_fix_fresh(&latest,2000));
    f.valid=true;assert(!map_fix_accept(&latest,&f)); // old GPS cannot revive an invalidated sequence
    f.sequence=1;assert(map_fix_accept(&latest,&f));
    put16(b+16,3000);assert(!map_fix_decode(&f,b,20,2000));put16(b+16,0);
    put16(b+10,36000);assert(!map_fix_decode(&f,b,20,2000));put16(b+10,0);
    put16(b+12,10001);assert(!map_fix_decode(&f,b,20,2000));put16(b+12,0);
    b[1]=8;assert(!map_fix_decode(&f,b,20,2000));b[1]=0;
    assert(map_fix_decode(&f,b,20,2000)&&!f.valid);assert(!map_fix_decode(&f,b,19,2000));
    uint8_t legacy[12]={1,0};assert(map_fix_decode(&f,legacy,12,1000));latest=(map_fix){0};
    assert(map_fix_accept(&latest,&f));f.received_ms=2000;assert(!map_fix_accept(&latest,&f));
    f=(map_fix){.valid=true,.version=2,.received_ms=1000,.speed_cm_s=1500,.accuracy_cm=800};
    assert(!map_fix_fresh(&f,4000)&&map_fix_display_visible(&f,7000,true));
    assert(map_fix_display_visible(&f,60999,true)&&!map_fix_display_visible(&f,61000,true));
    f.speed_cm_s=0;assert(map_fix_display_visible(&f,120999,true)&&!map_fix_display_visible(&f,121000,true));
    assert(!map_fix_display_visible(&f,61000,false));f.accuracy_cm=3000;assert(!map_fix_display_visible(&f,61000,true));
    f.accuracy_cm=800;f.valid=false;assert(!map_fix_display_visible(&f,2000,true));
    puts("map V2: source age, duplicates, sequence order/wrap, invalidation, validation and V1 compatibility passed");
}
