#include "map_phone.h"
#include <assert.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
int main(int argc,char **argv)
{
    assert(argc==2);FILE *file=fopen(argv[1],"rb");assert(file);
    assert(map_phone_init());map_phone_demand(150,0,356812360,1397671250);
    uint8_t probe[]={82,7},enable[]={82,0,1,2};assert(map_phone_receive(probe,2,0));assert(map_phone_receive(enable,4,0));
    uint16_t *out=malloc(640*640*2);assert(out);memset(out,0,640*640*2);unsigned blocks=0,frames=0;
    for(;;){
        int low=fgetc(file);if(low==EOF)break;int high=fgetc(file);assert(high!=EOF);unsigned n=low+(high<<8);uint8_t packet[512];assert(n<=512&&fread(packet,1,n,file)==n);
        assert(map_phone_receive(packet,n,100));
        if(packet[1]==3){
            uint8_t status[32];map_phone_frame frame;unsigned steps=0;
            do { assert(!map_phone_step(out,640*640,&frame,100));map_phone_status(status,100);assert(++steps<1000); }while(status[7]!=0);
            blocks++;
        }
        frames++;
    }
    assert(blocks==9);map_phone_frame frame;unsigned copies=0;
    while(!map_phone_mosaic(out,&frame,0,0))assert(++copies<1000);
    assert(frame.kind==2&&frame.width_m==150&&frame.span>0);unsigned changes=0;
    for(unsigned i=1;i<640*640;i++)if(out[i]!=out[i-1])changes++;
    assert(changes>1000);free(out);fclose(file);
    printf("Real Swift R2 -> C receiver -> nine public map tiles -> atomic mosaic: passed (%u BLE packets, %u copy slices)\n",frames,copies+1);
}
