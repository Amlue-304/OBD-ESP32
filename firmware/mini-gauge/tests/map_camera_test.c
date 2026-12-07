#include "map_camera.h"
#include <assert.h>
#include <math.h>
#include <stdbool.h>
#include <stdio.h>
#include <stdlib.h>
#define OUTSIDE UINT16_MAX
int main(void)
{
    uint16_t source[64*64];for(unsigned i=0;i<64*64;i++)source[i]=i;
    const unsigned sizes[][2]={{1,1},{15,17},{16,16},{17,31},{53,49},{466,466}};
    const unsigned headings[]={0,1,137,450,899,900,1234,1799,1800,2211,2700,3150,3599};
    for(unsigned size=0;size<sizeof sizes/sizeof *sizes;size++){
        unsigned w=sizes[size][0],h=sizes[size][1];
        uint16_t *allocation=malloc((w*h+2)*sizeof(uint16_t));assert(allocation);
        allocation[0]=0x5a5a;allocation[w*h+1]=0xa5a5;
        for(unsigned pan=0;pan<3;pan++)for(unsigned a=0;a<sizeof headings/sizeof *headings;a++){
            int cx=pan==0?32:pan==1?-10:75,cy=pan==0?32:pan==1?75:-10;
            unsigned heading=headings[a];double angle=heading*3.14159265358979323846/1800;
            map_camera_render(source,64,64,allocation+1,w,h,cx,cy,heading,OUTSIDE);
            for(unsigned y=0;y<h;y++)for(unsigned x=0;x<w;x++){
                /* Independent double-precision inverse projection. At a
                 * rounding boundary fixed point may choose the adjacent texel. */
                double dx=(int)x-(int)w/2,dy=(int)y-(int)h/2;
                long sx=lround(cx+cos(angle)*dx-sin(angle)*dy);
                long sy=lround(cy+sin(angle)*dx+cos(angle)*dy);
                uint16_t actual=allocation[1+y*w+x];
                bool exact=sx>=0&&sx<64&&sy>=0&&sy<64;
                if(actual==OUTSIDE){
                    assert(!exact||sx==0||sx==63||sy==0||sy==63);
                }else{
                    assert(actual<64*64);
                    assert(labs(actual%64-sx)<=1&&labs(actual/64-sy)<=1);
                    if(heading%900==0)assert(exact&&actual==source[sy*64+sx]);
                }
            }
            assert(allocation[0]==0x5a5a&&allocation[w*h+1]==0xa5a5);
        }
        free(allocation);
    }
    uint16_t untouched=123;map_camera_render(NULL,64,64,&untouched,1,1,0,0,0,0);assert(untouched==123);
    puts("Camera sampler: independent projection at 13 angles, bounds, off-map pans, partial tiles, 1px/466px outputs and guard bytes passed");
}
