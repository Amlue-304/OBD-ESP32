#include "map_tile_order.h"
#include <assert.h>
#include <stdio.h>
int main(void){
 int xs[]={10,11,10,11},ys[]={20,20,21,21};
 map_tile_order(11.1,21.2,16384,xs,ys,4);assert(xs[0]==11&&ys[0]==21);
 int a[]={16383,0},b[]={0,0};map_tile_order(.1,.5,16384,a,b,2);assert(a[0]==0);
 int c[]={0,16383},d[]={0,0};map_tile_order(16383.9,.5,16384,c,d,2);assert(c[0]==16383);
 for(int x=0;x<100;x++){int u[]={10,11,10,11},v[]={20,20,21,21};double cx=10+x*.02,cy=20+x*.017;
 map_tile_order(cx,cy,16384,u,v,4);double prev=-1;
 for(int i=0;i<4;i++){double dx=u[i]+.5-cx,dy=v[i]+.5-cy,dist=dx*dx+dy*dy;assert(dist>=prev);prev=dist;}}
 puts("Centre-first and wrapped tile ordering passed");return 0;}
