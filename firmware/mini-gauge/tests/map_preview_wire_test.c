#include "map_phone.h"
#include <assert.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
int main(int argc,char **argv)
{
    assert(argc==3);unsigned width=atoi(argv[2]);assert(width==150||width==400||width==1000);
    assert(map_phone_init());map_phone_demand(width,0,356812360,1397671250);
    uint8_t probe[]={82,7},on[]={82,0,1,2};assert(map_phone_receive(probe,2,0));assert(map_phone_receive(on,4,0));
    FILE *file=fopen(argv[1],"rb");assert(file);unsigned packets=0;
    for(;;){int lo=fgetc(file);if(lo==EOF)break;int hi=fgetc(file);assert(hi!=EOF);unsigned n=lo+(hi<<8);uint8_t p[512];assert(n<=512&&fread(p,1,n,file)==n);assert(map_phone_receive(p,n,0));packets++;}
    fclose(file);uint16_t *pixels=malloc(640*640*2+2);assert(pixels);pixels[640*640]=0xbeef;
    map_phone_frame frame;unsigned slices=0;while(!map_phone_step(pixels,640*640,&frame,0))assert(++slices<1000);
    assert(frame.kind==3&&frame.width_m==width&&pixels[640*640]==0xbeef);unsigned changes=0;
    for(unsigned i=1;i<640*640;i++)if(pixels[i]!=pixels[i-1])changes++;
    assert(changes>500);free(pixels);printf("Swift indexed preview -> C atomic expansion passed: width=%u packets=%u slices=%u\n",width,packets,slices+1);
}
