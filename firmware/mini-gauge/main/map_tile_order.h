#pragma once
#include <math.h>
/* Sort a bounded tile set by distance from the current position to its centre.
 * Wrapped x distance keeps the ordering correct across the date line. */
static inline void map_tile_order(double cx,double cy,int world,int *xs,int *ys,int count)
{
    for(int i=0;i<count;i++)for(int j=i+1;j<count;j++){
        double ax=fabs(xs[i]+0.5-cx),bx=fabs(xs[j]+0.5-cx);
        ax=fmin(ax,world-ax);bx=fmin(bx,world-bx);
        double ay=ys[i]+0.5-cy,by=ys[j]+0.5-cy;
        if(bx*bx+by*by<ax*ax+ay*ay){int x=xs[i],y=ys[i];xs[i]=xs[j];ys[i]=ys[j];xs[j]=x;ys[j]=y;}
    }
}
