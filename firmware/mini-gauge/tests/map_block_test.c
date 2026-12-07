#include "map_phone.h"
#include "map_block_cache.h"
#include <assert.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <zlib.h>
static uint32_t u32(const uint8_t *p){return p[0]|((uint32_t)p[1]<<8)|((uint32_t)p[2]<<16)|((uint32_t)p[3]<<24);}
static void put(uint8_t *p,uint32_t x){for(unsigned i=0;i<4;i++)p[i]=x>>(i*8);}
static void coordinate(double x,double y,unsigned n,int32_t *lat,int32_t *lon)
{*lat=lround(atan(sinh(3.14159265358979323846*(1-2*y/n)))*180/3.14159265358979323846*1e7);*lon=lround((x/n*360-180)*1e7);}
static unsigned colour(int64_t x,int64_t y){return (unsigned)((x*11+y*37)&65535);}
int main(void)
{
    map_block_cache c;map_block_init(&c,malloc);
    const int32_t ref=357000000;unsigned n=map_grid_count(ref,150);assert(n>1000);
    double wx,wy;map_vector_world(356812360,1397671250,&wx,&wy);int gx=floor(wx*n/MAP_VECTOR_WORLD),gy=floor(wy*n/MAP_VECTOR_WORLD);
    int32_t lat,lon;coordinate(gx+.5,gy+.5,n,&lat,&lon);
    map_grid_key key={.reference_latitude=ref,.source=123,.width=150,.theme=0};
    for(int dy=-1;dy<=1;dy++)for(int dx=-1;dx<=1;dx++){
        key.x=gx+dx;key.y=gy+dy;int slot=map_block_reserve(&c,&key,lat,lon);assert(slot>=0);
        for(int y=0;y<256;y++)for(int x=0;x<256;x++)c.slots[slot].pixels[y*256+x]=colour((int64_t)key.x*256+x,(int64_t)key.y*256+y);
        map_block_commit(&c,slot,&key,(key.x*713)^key.y);
    }
    uint16_t *out=malloc(640*640*2);assert(out);memset(out,0xa5,640*640*2);
    assert(map_block_begin(&c,lat,lon,150,0,0,0));uint32_t pins=c.pinned;assert(__builtin_popcount(pins)==9);
    key.x=gx+3;key.y=gy;int slot=map_block_reserve(&c,&key,lat,lon);assert(slot>=0&&!(pins&(1u<<slot)));
    map_block_mosaic frame;unsigned steps=0;
    while(!map_block_step(&c,out,&frame)){assert(++steps<100);}
    assert(steps==79&&frame.width==150&&frame.theme==0);
    assert(c.front_revision!=c.revision); /* Reservation happened during compose. */
    for(int y=0;y<640;y++)for(int x=0;x<640;x++)assert(out[y*640+x]==colour((int64_t)gx*256-192+x,(int64_t)gy*256-192+y));
    assert(!map_block_begin(&c,lat,lon,150,0,0,0));
    unsigned scans=c.lookup_scans;
    for(unsigned i=0;i<500;i++)assert(!map_block_begin(&c,lat,lon,150,0,0,0));
    assert(c.lookup_scans==scans);
    coordinate(gx+.6,gy+.5,n,&lat,&lon);assert(!map_block_begin(&c,lat,lon,150,0,0,0));assert(c.lookup_scans==scans);
    /* A real replacement invalidates both fast paths, even at the same pose. */
    map_grid_key replaced=c.slots[c.indices[4]].key;
    int replacement=map_block_reserve(&c,&replaced,lat,lon);assert(replacement>=0);
    for(int y=0;y<256;y++)for(int x=0;x<256;x++)c.slots[replacement].pixels[y*256+x]=colour((int64_t)replaced.x*256+x,(int64_t)replaced.y*256+y);
    map_block_commit(&c,replacement,&replaced,0xabc123);
    assert(map_block_begin(&c,lat,lon,150,0,0,0)&&c.lookup_scans>scans);
    while(!map_block_step(&c,out,&frame)){}
    assert(!map_block_begin(&c,lat,lon,150,0,0,0));
    coordinate(gx+.8,gy+.5,n,&lat,&lon);assert(map_block_begin(&c,lat,lon,150,0,0,0));map_block_cancel_mosaic(&c);
    assert(map_block_begin(&c,lat,lon,150,0,0,0));map_block_cancel_mosaic(&c);
    assert(!map_block_begin(&c,lat,lon,150,1,0,0));
    /* Missing coverage is cheap to poll but must be reconsidered on revision. */
    scans=c.lookup_scans;for(unsigned i=0;i<500;i++)assert(!map_block_begin(&c,lat,lon,150,1,0,0));assert(c.lookup_scans==scans);
    /* A radio-side cache clear must not free a tile while LVGL owns a view. */
    map_grid_view view;
    assert(map_block_begin(&c,lat,lon,150,0,0,0));
    assert(map_block_take_view(&c,&view,&frame)&&frame.tiles==9);
    uint32_t displayed=c.display_pins;
    assert(__builtin_popcount(displayed)==9);
    map_block_clear(&c);
    assert(c.retired==displayed&&view.pixels[4][0]==colour((int64_t)gx*256,(int64_t)gy*256));
    slot=map_block_reserve(&c,&replaced,lat,lon);
    assert(slot>=0&&!(displayed&(1u<<slot)));
    map_block_release_view(&c);
    assert(!c.retired&&!c.display_pins);
    for(unsigned i=0;i<MAP_GRID_SLOTS;i++)if(displayed&(1u<<i))assert(!c.slots[i].pixels);
    map_block_clear(&c);free(out);
    /* A real preview remains behind progressively received detail tiles.
     * No third framebuffer is needed, and it is never marked fully detailed. */
    {
        map_block_cache p;map_block_init(&p,malloc);
        uint16_t *front=malloc(640*640*2),*back=malloc(640*640*2);assert(front&&back);
        for(unsigned i=0;i<640*640;i++)front[i]=0xf00d;
        coordinate(gx+.5,gy+.5,n,&lat,&lon);
        map_block_mosaic preview={lat,lon,466/map_grid_scale(n),150,0,0};
        map_grid_key part={.x=gx,.y=gy,.reference_latitude=ref,.source=123,.width=150,.theme=0};
        int first=map_block_reserve(&p,&part,lat,lon);assert(first>=0);
        for(unsigned y=0;y<256;y++)for(unsigned x=0;x<256;x++)p.slots[first].pixels[y*256+x]=colour((int64_t)gx*256+x,(int64_t)gy*256+y);
        map_block_commit(&p,first,&part,1);
        assert(!map_block_begin(&p,lat,lon,150,0,0,0));
        map_block_use_front(&p,front,&preview);
        assert(map_block_begin(&p,lat,lon,150,0,0,0)&&__builtin_popcount(p.pinned)==1);
        unsigned slices=0;while(!map_block_step(&p,back,&frame))assert(++slices<100);
        assert(frame.tiles==1&&!p.front_complete&&back[0]==0xf00d);
        assert(back[320*640+320]==colour((int64_t)gx*256+128,(int64_t)gy*256+128));
        for(unsigned i=0;i<640*640;i++)assert(front[i]==0xf00d);
        part.x=gx+1;int second=map_block_reserve(&p,&part,lat,lon);assert(second>=0);
        for(unsigned y=0;y<256;y++)for(unsigned x=0;x<256;x++)p.slots[second].pixels[y*256+x]=colour((int64_t)part.x*256+x,(int64_t)part.y*256+y);
        map_block_commit(&p,second,&part,2);
        map_block_use_front(&p,back,&preview);assert(map_block_begin(&p,lat,lon,150,0,0,0));
        assert(!map_block_step(&p,back,&frame)&&!p.composing); /* No read/write alias. */
        map_block_use_front(&p,front,&preview);assert(map_block_begin(&p,lat,lon,150,0,0,0));
        while(!map_block_step(&p,back,&frame)){}
        assert(frame.tiles==2&&!p.front_complete);
        int32_t far_lat,far_lon;coordinate(gx+5.5,gy+.5,n,&far_lat,&far_lon);
        assert(!map_block_begin(&p,far_lat,far_lon,150,0,0,0));
        preview.theme=1;p.revision++;map_block_use_front(&p,front,&preview);
        assert(!map_block_begin(&p,lat,lon,150,0,0,0));
        preview.theme=0;map_block_use_front(&p,front,&preview);
        for(int dy=-1;dy<=1;dy++)for(int dx=-1;dx<=1;dx++){
            part.x=gx+dx;part.y=gy+dy;if(map_block_find(&p,&part)>=0)continue;
            int slot=map_block_reserve(&p,&part,lat,lon);assert(slot>=0);
            for(unsigned y=0;y<256;y++)for(unsigned x=0;x<256;x++)p.slots[slot].pixels[y*256+x]=colour((int64_t)part.x*256+x,(int64_t)part.y*256+y);
            map_block_commit(&p,slot,&part,3+dy*3+dx);
        }
        assert(map_block_begin(&p,lat,lon,150,0,0,0));while(!map_block_step(&p,back,&frame)){}
        assert(frame.tiles==9&&p.front_complete);
        for(unsigned y=0;y<640;y++)for(unsigned x=0;x<640;x++)assert(back[y*640+x]==colour((int64_t)gx*256-192+x,(int64_t)gy*256-192+y));
        map_block_clear(&p);free(front);free(back);
        puts("Progressive detail: first tile, preview preservation, alias/region/style guards and exact full mosaic passed");
    }
    /* R2 wire, UI status cannot steal inventory replies, bounded decode,
     * reconnect inventory, explicit disable and R1 negotiation compatibility. */
    assert(map_phone_init());map_phone_demand(150,0,lat,lon);
    uint8_t status[32],probe[]={82,7},enable[]={82,0,1,2};
    map_phone_status(status,0);assert(status[2]==1);assert(map_phone_receive(probe,2,0));assert(map_phone_receive(enable,4,0));
    map_phone_status(status,0);assert(status[2]==2&&(u32(status+16)&MAP_PHONE_EMPTY_INVENTORY));
    uint16_t *raw=malloc(256*256*2),*back=malloc(640*640*2);assert(raw&&back);
    for(unsigned i=0;i<256*256;i++)raw[i]=i%13;
    uint8_t bytes[262144];uLongf length=sizeof bytes;assert(compress2(bytes,&length,(void *)raw,256*256*2,3)==Z_OK);
    uint8_t begin[40]={82,1};put(begin+4,1);put(begin+8,gx);put(begin+12,gy);begin[16]=150;begin[19]=2;
    put(begin+20,length);put(begin+24,crc32(0,bytes,length));put(begin+28,u32(status+28));put(begin+32,ref);put(begin+36,123);
    assert(map_phone_receive(begin,40,100));
    for(unsigned at=0;at<length;){uint8_t p[512]={82,2};unsigned size=length-at;if(size>502)size=502;put(p+2,1);put(p+6,at);memcpy(p+10,bytes+at,size);assert(map_phone_receive(p,size+10,200));at+=size;}
    uint8_t commit[6]={82,3};put(commit+2,1);assert(map_phone_receive(commit,6,200));
    map_phone_frame f;
    for(unsigned i=0;i<100;i++)assert(!map_phone_step(back,640*640,&f,200));
    map_phone_status(status,200);assert(status[7]==0&&u32(status+8)==1);slot=u32(status+12)&255;assert(slot<16);
    assert(!(u32(status+16)&MAP_PHONE_EMPTY_INVENTORY));
    uint16_t *base=malloc(640*640*2);assert(base);for(unsigned i=0;i<640*640;i++)base[i]=0x1234;
    map_phone_frame source={.latitude_e7=lat,.longitude_e7=lon,.width_m=150,.theme=0,.span=map_scale_span(lat,150)};
    map_phone_use_front(base,&source);unsigned partial_steps=0;
    while(!map_phone_mosaic(back,&f,0,0))assert(++partial_steps<100);
    assert(f.kind==2);map_phone_status(status,200);assert(!(u32(status+16)&4));
    map_phone_use_front(NULL,NULL);free(base);
    uint8_t select[]={82,6,slot};assert(map_phone_receive(select,3,200));map_phone_status(status,200);assert(status[1]=='R');
    map_phone_read(status,200);assert(status[1]=='I'&&status[11]==1&&u32(status+16)==(unsigned)gx);
    map_phone_disconnect();map_phone_status(status,300);assert(status[2]==1);assert(map_phone_receive(probe,2,300));
    assert(map_phone_receive(select,3,300));map_phone_read(status,300);assert(status[1]=='I'&&status[11]==1);
    map_phone_suspend();assert(!map_phone_active());map_phone_resume_cached();assert(map_phone_active());
    uint8_t off[]={82,0,0,2};assert(map_phone_receive(off,4,300));assert(map_phone_receive(select,3,300));map_phone_read(status,300);assert(!status[11]);
    free(raw);free(back);puts("Block seams, atomic mosaic, pan threshold, pinned eviction, R2 wire, inventory and reconnect checks passed");
}
