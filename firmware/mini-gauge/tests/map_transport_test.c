#include "map_vector.h"
#include "map_transport_fixture.h"
#include <assert.h>
#include <stdio.h>
int main(void)
{
 map_segment out[32];size_t count;unsigned extent;
 assert(map_vector_decode(transport_fixture,sizeof transport_fixture,out,32,&count,&extent)==MAP_VECTOR_OK&&count==7&&extent==4096);
 unsigned flags[]={0,MAP_ROAD_BRIDGE|MAP_ROAD_ONEWAY,MAP_ROAD_TUNNEL,MAP_LINE_RAIL,MAP_LINE_SUBWAY|MAP_ROAD_TUNNEL,MAP_LINE_LIGHT_RAIL,MAP_LINE_TRAM};
 int layers[]={0,2,-2,0,-1,0,0};bool road[]={true,true,true,false,false,false,false};
 for(unsigned i=0;i<count;i++){assert(out[i].flags==flags[i]&&map_segment_layer(&out[i])==layers[i]&&map_segment_is_road(&out[i])==road[i]);if(road[i])assert(map_segment_rank(&out[i])==2);}
 assert(map_vector_decode(transport_fixture,sizeof transport_fixture,out,3,&count,&extent)==MAP_VECTOR_LIMIT&&count==3);
 for(unsigned i=0;i<count;i++)assert(map_segment_is_road(&out[i]));
 _Static_assert(sizeof(map_segment)==10,"no per-line memory growth");
 puts("Transport: railway/subway/light rail/tram, bridge/tunnel, signed height, one-way, pedestrian rejection and 10-byte representation passed");
}
