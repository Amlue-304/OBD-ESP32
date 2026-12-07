#include "map_raster.h"
#include <assert.h>
#include <math.h>
#include <stddef.h>
#include <stdio.h>
#include <stdint.h>
#define W 48
#define H 40
static uint32_t random_state=761;
static unsigned next(void){random_state=random_state*1664525u+1013904223u;return random_state;}
int main(void)
{
    uint16_t guarded[W*H+32],*pixels=guarded+16;
    for(unsigned i=0;i<sizeof(guarded)/sizeof(*guarded);i++)guarded[i]=0x1234;
    for(unsigned trial=0;trial<500;trial++){
        int x1=(int)(next()%110)-30,y1=(int)(next()%100)-30;
        int x2=(int)(next()%110)-30,y2=(int)(next()%100)-30;
        unsigned width=1+next()%96;
        if(trial==0){x1=x2=20;y1=y2=20;}
        map_raster_clear(pixels,W,H,0);
        map_raster_line(pixels,W,H,x1,y1,x2,y2,width,0xffff);
        /* Independent geometric oracle: distance to the finite segment. Ignore
         * exact-edge tie breaking, which differs between polygon scanlines. */
        double dx=x2-x1,dy=y2-y1,square=dx*dx+dy*dy,radius=width*.5;
        for(int y=0;y<H;y++)for(int x=0;x<W;x++){
            double px=x+.5,py=y+.5,t=square?((px-x1)*dx+(py-y1)*dy)/square:0;
            t=fmax(0,fmin(1,t));double distance=hypot(px-x1-t*dx,py-y1-t*dy);
            if(distance<radius-.001)assert(pixels[y*W+x]==0xffff);
            if(distance>radius+.001)assert(pixels[y*W+x]==0);
        }
        for(unsigned i=0;i<16;i++)assert(guarded[i]==0x1234&&guarded[16+W*H+i]==0x1234);
    }
    map_raster_clear(pixels,W,H,0);
    map_raster_line(pixels,W,H,-32768,-32768,32767,32767,12,0xffff);
    map_raster_line(pixels,W,H,32767,-32768,32767,32767,12,0xffff);
    map_raster_line(NULL,W,H,0,0,20,20,8,0xffff);
    for(unsigned i=0;i<16;i++)assert(guarded[i]==0x1234&&guarded[16+W*H+i]==0x1234);
    puts("map raster: 500 independent capsule checks, degenerate lines, clipping and bounds passed");
}
