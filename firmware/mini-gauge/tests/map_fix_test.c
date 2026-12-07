#include "map_fix.h"
#include <assert.h>
#include <stdint.h>
#include <stdio.h>
static void put32(uint8_t *p, int32_t v){uint32_t u=(uint32_t)v;for(int i=0;i<4;i++)p[i]=(uint8_t)(u>>(8*i));}
int main(void){uint8_t b[12]={1,0};put32(b+2,356812360);put32(b+6,1397671250);b[10]=0xff;b[11]=0xff;map_fix f={0};int x,y;
assert(map_fix_decode(&f,b,sizeof b,100));assert(map_fix_fresh(&f,100));assert(map_fix_fresh(&f,10099));assert(!map_fix_fresh(&f,10100));assert(!map_fix_fresh(&f,99));assert(map_fix_tokyo_pixel(&f,&x,&y)&&x==233&&y==233);
assert(!map_fix_decode(&f,b,11,100));b[0]=2;assert(!map_fix_decode(&f,b,12,100));b[0]=1;b[1]=1;assert(!map_fix_decode(&f,b,12,100));b[1]=0;b[10]=0x68;b[11]=1;assert(!map_fix_decode(&f,b,12,100));b[10]=0;b[11]=0;put32(b+2,-860000000);assert(!map_fix_decode(&f,b,12,100));put32(b+2,0);put32(b+6,0);assert(map_fix_decode(&f,b,12,100));assert(!map_fix_tokyo_pixel(&f,&x,&y));puts("map fix validation passed");}
