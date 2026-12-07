#include "map_raster.h"
#include <math.h>
#include <stddef.h>
#include <stdlib.h>
static void span(uint16_t *pixels,int width,int height,int y,float left,float right,uint16_t color)
{
    if(y<0||y>=height||right<0||left>=width)return;
    int first=(int)ceilf(fmaxf(left-.5f,0)),last=(int)floorf(fminf(right-.5f,width-1));
    for(int x=first;x<=last;x++)pixels[(size_t)y*width+x]=color;
}
static void disc(uint16_t *pixels,int width,int height,float cx,float cy,float radius,uint16_t color)
{
    int first=(int)fmaxf(floorf(cy-radius),0),last=(int)fminf(ceilf(cy+radius),height-1);
    for(int y=first;y<=last;y++){
        float dy=y+.5f-cy,square=radius*radius-dy*dy;
        if(square<0)continue;
        float dx=sqrtf(square);span(pixels,width,height,y,cx-dx,cx+dx,color);
    }
}
void map_raster_clear(uint16_t *pixels,int width,int height,uint16_t color)
{
    if(!pixels||width<=0||height<=0)return;
    for(size_t i=0;i<(size_t)width*height;i++)pixels[i]=color;
}
void map_raster_line(uint16_t *pixels,int width,int height,int x1,int y1,int x2,int y2,
                     unsigned thickness,uint16_t color)
{
    if(!pixels||width<=0||height<=0||!thickness||thickness>96)return;
    float radius=thickness*.5f,dx=(float)x2-x1,dy=(float)y2-y1,length=sqrtf(dx*dx+dy*dy);
    if(length>0){
        float nx=-dy*radius/length,ny=dx*radius/length;
        float xs[]={x1+nx,x2+nx,x2-nx,x1-nx},ys[]={y1+ny,y2+ny,y2-ny,y1-ny};
        float low=ys[0],high=ys[0];
        for(unsigned i=1;i<4;i++){low=fminf(low,ys[i]);high=fmaxf(high,ys[i]);}
        int first=(int)fmaxf(floorf(low),0),last=(int)fminf(ceilf(high),height-1);
        for(int y=first;y<=last;y++){
            float scan=y+.5f,left=INFINITY,right=-INFINITY;
            for(unsigned i=0;i<4;i++){
                unsigned j=(i+1)%4;
                if(!((ys[i]<=scan&&ys[j]>scan)||(ys[j]<=scan&&ys[i]>scan)))continue;
                float x=xs[i]+(xs[j]-xs[i])*(scan-ys[i])/(ys[j]-ys[i]);
                left=fminf(left,x);right=fmaxf(right,x);
            }
            if(left<=right)span(pixels,width,height,y,left,right,color);
        }
    }
    disc(pixels,width,height,x1,y1,radius,color);
    disc(pixels,width,height,x2,y2,radius,color);
}
static int float_order(const void *a,const void *b)
{
    float x=*(const float *)a,y=*(const float *)b;return (x>y)-(x<y);
}
bool map_raster_polygon_begin(map_polygon_job *job,int width,int height,const map_pointf *points,size_t point_count,
                             const uint16_t *rings,size_t ring_count)
{
    *job=(map_polygon_job){0};
    if(width<=0||height<=0||!points||!rings||!point_count)return false;
    size_t sum=0;
    for(size_t r=0;r<ring_count;r++){if(rings[r]<3||rings[r]>point_count-sum)return false;sum+=rings[r];}
    if(sum!=point_count)return false;
    float low=INFINITY,high=-INFINITY,left=INFINITY,right=-INFINITY;
    for(size_t i=0;i<point_count;i++){
        if(!isfinite(points[i].x)||!isfinite(points[i].y)||fabsf(points[i].x)>1e8f||fabsf(points[i].y)>1e8f)return false;
        low=fminf(low,points[i].y);high=fmaxf(high,points[i].y);
        left=fminf(left,points[i].x);right=fmaxf(right,points[i].x);
    }
    if(high<0||low>=height||right<0||left>=width)return false;
    *job=(map_polygon_job){.points=points,.rings=rings,.ring_count=ring_count,
        .y=(int)fmaxf(floorf(low),0),.last=(int)fminf(ceilf(high),height-1),.active=true};
    return true;
}
bool map_raster_polygon_step(map_polygon_job *job,uint16_t *pixels,int width,int height,float *scratch,uint16_t color,unsigned rows)
{
    if(!job||!job->active||!pixels||!scratch)return true;
    for(unsigned row=0;row<rows&&job->y<=job->last;row++,job->y++){
        size_t count=0,offset=0;float scan=job->y+.5f;
        for(size_t r=0;r<job->ring_count;r++){
            size_t n=job->rings[r];
            for(size_t i=0;i<n;i++){
                map_pointf a=job->points[offset+i],b=job->points[offset+(i+1)%n];
                if((a.y<=scan&&b.y>scan)||(b.y<=scan&&a.y>scan))
                    scratch[count++]=a.x+(b.x-a.x)*(scan-a.y)/(b.y-a.y);
            }
            offset+=n;
        }
        qsort(scratch,count,sizeof(*scratch),float_order);
        for(size_t i=0;i+1<count;i+=2)span(pixels,width,height,job->y,scratch[i],scratch[i+1],color);
    }
    if(job->y>job->last)job->active=false;
    return !job->active;
}
void map_raster_polygon(uint16_t *pixels,int width,int height,const map_pointf *points,size_t point_count,
                        const uint16_t *rings,size_t ring_count,float *scratch,uint16_t color)
{
    map_polygon_job job;
    if(!pixels||!scratch||!map_raster_polygon_begin(&job,width,height,points,point_count,rings,ring_count))return;
    map_raster_polygon_step(&job,pixels,width,height,scratch,color,height);
}
