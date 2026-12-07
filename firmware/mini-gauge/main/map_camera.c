#include "map_camera.h"
#include <math.h>
#include <stdbool.h>

/* Small destination tiles keep adjacent source cache lines hot even at 90
 * degrees. A whole output scanline at that angle would stride through PSRAM
 * once per pixel and evict those lines before the following scanline. */
#define TILE 16
#define ONE 65536
static int32_t lesser(int32_t a,int32_t b){return a<b?a:b;}
static int32_t greater(int32_t a,int32_t b){return a>b?a:b;}
void map_camera_render(const uint16_t *source,unsigned width,unsigned height,
    uint16_t *target,unsigned tw,unsigned th,int cx,int cy,unsigned heading,uint16_t outside)
{
    if(!source||!target||!width||!height||!tw||!th)return;
    double angle=(heading%3600)*3.14159265358979323846/1800;
    int32_t c=lround(cos(angle)*ONE),s=lround(sin(angle)*ONE);
    for(unsigned by=0;by<th;by+=TILE)for(unsigned bx=0;bx<tw;bx+=TILE){
        unsigned bw=tw-bx<TILE?tw-bx:TILE,bh=th-by<TILE?th-by:TILE;
        int32_t dx=(int)bx-(int)tw/2,dy=(int)by-(int)th/2;
        int32_t sx=cx*ONE+c*dx-s*dy+ONE/2,sy=cy*ONE+s*dx+c*dy+ONE/2;
        int32_t xx=(int32_t)(bw-1)*c,xy=(int32_t)(bw-1)*s,yx=-(int32_t)(bh-1)*s,yy=(int32_t)(bh-1)*c;
        bool inside=sx+lesser(0,xx)+lesser(0,yx)>=0&&sx+greater(0,xx)+greater(0,yx)<(int32_t)width*ONE&&
            sy+lesser(0,xy)+lesser(0,yy)>=0&&sy+greater(0,xy)+greater(0,yy)<(int32_t)height*ONE;
        for(unsigned y=0;y<bh;y++){
            int32_t xq=sx-s*(int)y,yq=sy+c*(int)y;
            uint16_t *row=target+(by+y)*tw+bx;
            if(inside){
                for(unsigned x=0;x<bw;x++,xq+=c,yq+=s)row[x]=source[(yq>>16)*width+(xq>>16)];
            }else{
                for(unsigned x=0;x<bw;x++,xq+=c,yq+=s){
                    unsigned ix=xq>>16,iy=yq>>16;
                    row[x]=ix<width&&iy<height?source[iy*width+ix]:outside;
                }
            }
        }
    }
}
