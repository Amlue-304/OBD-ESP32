#include "map_vector.h"
#include <math.h>
#include <string.h>

typedef struct {const uint8_t *p,*end;} bytes;
typedef struct {uint32_t number,wire;uint64_t integer;bytes data;} field;
static bool varint(bytes *b,uint64_t *out)
{
    uint64_t value=0;
    for(unsigned i=0;i<10;i++){
        if(b->p==b->end)return false;
        uint8_t c=*b->p++;
        if(i==9&&c>1)return false;
        value|=(uint64_t)(c&127)<<(i*7);
        if(!(c&128)){*out=value;return true;}
    }
    return false;
}
static bool next(bytes *b,field *f)
{
    uint64_t key,n;memset(f,0,sizeof(*f));
    if(!varint(b,&key)||key>UINT32_MAX||!(key>>3))return false;
    f->number=key>>3;f->wire=key&7;
    switch(f->wire){
    case 0:return varint(b,&f->integer);
    case 1:n=8;break;
    case 2:if(!varint(b,&n))return false;break;
    case 5:n=4;break;
    default:return false;
    }
    if(n>(uint64_t)(b->end-b->p))return false;
    f->data=(bytes){b->p,b->p+(size_t)n};b->p+=(size_t)n;return true;
}
static bool equal(bytes b,const char *s){return (size_t)(b.end-b.p)==strlen(s)&&!memcmp(b.p,s,strlen(s));}
static unsigned road_level(bytes b)
{
    if(equal(b,"motorway")||equal(b,"motorway_link")||equal(b,"trunk")||equal(b,"trunk_link"))return 3;
    if(equal(b,"primary")||equal(b,"secondary")||equal(b,"tertiary"))return 2;
    if(equal(b,"minor")||equal(b,"service")||equal(b,"residential")||equal(b,"unclassified"))return 1;
    return 0;
}
static bool geometry(bytes b,unsigned level,unsigned flags,map_segment *out,size_t capacity,size_t *count,bool *limited)
{
    int64_t x=0,y=0;bool moved=false;
    while(b.p<b.end){
        uint64_t cmd;
        if(!varint(&b,&cmd)||cmd>UINT32_MAX)return false;
        uint32_t id=cmd&7,n=cmd>>3;
        if((id!=1&&id!=2)||!n||n>(size_t)(b.end-b.p)/2)return false;
        if(id==2&&!moved)return false;
        while(n--){
            uint64_t a,c;if(!varint(&b,&a)||!varint(&b,&c)||a>UINT32_MAX||c>UINT32_MAX)return false;
            int64_t nx=x+((a&1)?-(int64_t)(a>>1)-1:(int64_t)(a>>1));
            int64_t ny=y+((c&1)?-(int64_t)(c>>1)-1:(int64_t)(c>>1));
            if(nx<INT16_MIN||nx>INT16_MAX||ny<INT16_MIN||ny>INT16_MAX)return false;
            if(id==2&&(nx!=x||ny!=y)){
                if(*count<capacity)out[(*count)++]=(map_segment){x,y,nx,ny,level,flags};else *limited=true;
            }
            x=nx;y=ny;moved=true;
        }
    }
    return true;
}
typedef struct {unsigned index,level;} class_value;
typedef struct { unsigned index,rank,kind,brunnel,direction; int layer; bool numeric;  bool motorway;} line_value;
typedef struct { unsigned cls,sub,oneway,brunnel,layer; } line_keys;
static unsigned rail_kind(bytes value)
{
    if(equal(value,"rail")||equal(value,"narrow_gauge")||equal(value,"preserved"))return MAP_LINE_RAIL;
    if(equal(value,"light_rail"))return MAP_LINE_LIGHT_RAIL;
    if(equal(value,"subway")||equal(value,"transit"))return MAP_LINE_SUBWAY;
    if(equal(value,"tram"))return MAP_LINE_TRAM;
    return 0;
}
static bool small_integer(field property,int *out)
{
    int64_t n;
    if(property.wire==0){
        if(property.number==4)n=property.integer<=INT64_MAX?(int64_t)property.integer:-1-(int64_t)(UINT64_MAX-property.integer);
        else if(property.number==5||property.number==7){if(property.integer>31)return false;n=property.integer;}
        else if(property.number==6)n=(int64_t)(property.integer>>1)^-(int64_t)(property.integer&1);
        else return false;
    }else if(property.number==1&&property.wire==2){
        bytes v=property.data;bool negative=v.p<v.end&&*v.p=='-';if(negative)v.p++;
        if(v.p==v.end||v.end-v.p>2)return false;
        n=0;
        while(v.p<v.end){if(*v.p<'0'||*v.p>'9')return false;n=n*10+*v.p++-'0';}
        if(negative)n=-n;
    }else return false;
    if(n< -32||n>31)return false;
    *out=(int)n;return true;
}
static bool line_feature(bytes b,const line_keys *keys,const line_value *values,unsigned nvalues,
                         map_segment *out,size_t capacity,size_t *count,bool *limited,bool rails)
{
    bytes tags={0},geom={0};unsigned type=0;field f;
    while(b.p<b.end){
        if(!next(&b,&f))return false;
        if(f.number==2&&f.wire==2)tags=f.data;
        else if(f.number==3&&f.wire==0)type=f.integer;
        else if(f.number==4&&f.wire==2)geom=f.data;
    }
    if(type!=2||!tags.p||!geom.p)return true;
    unsigned rank=0,kind=0,subkind=0,flags=0;int layer=0;
    while(tags.p<tags.end){
        uint64_t key,value;if(!varint(&tags,&key)||!varint(&tags,&value))return false;
        for(unsigned i=0;i<nvalues;i++)if(value==values[i].index){
            const line_value *v=&values[i];
            if(key==keys->cls){rank=v->rank;kind=v->kind;if(v->motorway)flags|=MAP_ROAD_MOTORWAY;}
            if(key==keys->sub)subkind=v->kind;
            if(key==keys->oneway)flags|=v->direction;
            if(key==keys->brunnel)flags|=v->brunnel;
            if(key==keys->layer&&v->numeric)layer=v->layer;
            break;
        }
    }
    if(subkind)kind=subkind;
    if(kind)rank=0;
    if((!rank&&!kind)||(kind!=0)!=rails)return true;
    flags|=kind;
    unsigned packed=rank|(((unsigned)layer&63)<<2);
    return geometry(geom,packed,flags,out,capacity,count,limited);
}
static bool layer(bytes all,map_segment *out,size_t capacity,size_t *count,unsigned *extent,bool *limited)
{
    bytes b=all,name={0};field f;unsigned grid=4096;
    while(b.p<b.end){
        if(!next(&b,&f))return false;
        if(f.number==1&&f.wire==2)name=f.data;
        if(f.number==5&&f.wire==0){if(f.integer<16||f.integer>8192)return false;grid=f.integer;}
    }
    if(!name.p||!equal(name,"transportation"))return true;
    *extent=grid;
    line_keys keys={UINT32_MAX,UINT32_MAX,UINT32_MAX,UINT32_MAX,UINT32_MAX};
    line_value values[96];unsigned key_index=0,value_index=0,nvalues=0;b=all;
    while(b.p<b.end){
        if(!next(&b,&f))return false;
        if(f.number==3&&f.wire==2){
            if(equal(f.data,"class"))keys.cls=key_index;
            if(equal(f.data,"subclass"))keys.sub=key_index;
            if(equal(f.data,"oneway"))keys.oneway=key_index;
            if(equal(f.data,"brunnel"))keys.brunnel=key_index;
            if(equal(f.data,"layer"))keys.layer=key_index;
            key_index++;
        }
        if(f.number==4&&f.wire==2){
            bytes v=f.data;field property;line_value item={.index=value_index};
            while(v.p<v.end){
                if(!next(&v,&property))return false;
                if(property.number==1&&property.wire==2){
                    item.rank=road_level(property.data);item.kind=rail_kind(property.data);
                    item.motorway=equal(property.data,"motorway")||equal(property.data,"motorway_link");
                    if(equal(property.data,"bridge"))item.brunnel=MAP_ROAD_BRIDGE;
                    if(equal(property.data,"tunnel"))item.brunnel=MAP_ROAD_TUNNEL;
                    if(equal(property.data,"yes"))item.direction=MAP_ROAD_ONEWAY;
                }
                int number;if(small_integer(property,&number)){
                    item.numeric=true;item.layer=number;
                    if(number==1)item.direction=MAP_ROAD_ONEWAY;
                    if(number== -1)item.direction=MAP_ROAD_ONEWAY|MAP_ROAD_REVERSE;
                }
            }
            if(item.rank||item.kind||item.brunnel||item.numeric||item.direction){
                if(nvalues==96)return false;
                values[nvalues++]=item;
            }
            value_index++;
        }
    }
    if(keys.cls==UINT32_MAX)return true;
    /* Keep driving roads ahead of optional tracks when the shared line
     * capacity is exhausted, independent of feature order in this layer. */
    for(unsigned rails=0;rails<2;rails++){
        b=all;
        while(b.p<b.end){
            if(!next(&b,&f))return false;
            if(f.number==2&&f.wire==2&&!line_feature(f.data,&keys,values,nvalues,out,capacity,count,limited,rails!=0))return false;
        }
    }
    return true;
}
map_vector_result map_vector_decode(const uint8_t *data,size_t length,map_segment *out,size_t capacity,size_t *count,unsigned *extent)
{
    if(!data||!out||!count||!extent)return MAP_VECTOR_INVALID;
    *count=0;*extent=4096;bytes b={data,data+length};field f;bool limited=false;
    while(b.p<b.end){
        if(!next(&b,&f)||(f.number==3&&f.wire==2&&!layer(f.data,out,capacity,count,extent,&limited))){*count=0;return MAP_VECTOR_INVALID;}
    }
    return limited?MAP_VECTOR_LIMIT:MAP_VECTOR_OK;
}
bool map_vector_world(int32_t latitude_e7,int32_t longitude_e7,double *x,double *y)
{
    if(!x||!y||latitude_e7<-850000000||latitude_e7>850000000||longitude_e7<-1800000000||longitude_e7>1800000000)return false;
    const double pi=3.14159265358979323846;
    *x=(longitude_e7/1e7+180.0)/360.0*MAP_VECTOR_WORLD;
    if(*x>=MAP_VECTOR_WORLD)*x-=MAP_VECTOR_WORLD;
    *y=(1.0-asinh(tan(latitude_e7/1e7*pi/180))/pi)*MAP_VECTOR_WORLD/2;
    return true;
}
bool map_vector_unworld(double x,double y,int32_t *latitude_e7,int32_t *longitude_e7)
{
    if(!latitude_e7||!longitude_e7||!isfinite(x)||!isfinite(y))return false;
    const double pi=3.14159265358979323846;
    x=fmod(x,MAP_VECTOR_WORLD);if(x<0)x+=MAP_VECTOR_WORLD;
    double lon=x/MAP_VECTOR_WORLD*360.0-180.0,lat=atan(sinh(pi*(1.0-2.0*y/MAP_VECTOR_WORLD)))*180.0/pi;
    if(lat<-85||lat>85)return false;
    *latitude_e7=(int32_t)llround(lat*1e7);*longitude_e7=(int32_t)llround(lon*1e7);
    return true;
}
double map_vector_delta_x(double x,double center)
{
    double dx=x-center;
    if(dx>MAP_VECTOR_WORLD/2)dx-=MAP_VECTOR_WORLD;
    if(dx<-MAP_VECTOR_WORLD/2)dx+=MAP_VECTOR_WORLD;
    return dx;
}
static unsigned green_class(bytes value)
{
    static const char *names[]={"wood","forest","grass","park","meadow","garden","wetland","farmland",
        "recreation_ground","village_green","allotments","cemetery"};
    for(unsigned i=0;i<sizeof(names)/sizeof(*names);i++)if(equal(value,names[i]))return MAP_AREA_GREEN;
    return 0;
}
static void drop_polygon(map_area_mesh *mesh,size_t active)
{
    if(active==SIZE_MAX)return;
    mesh->vertex_count=mesh->polygons[active].first_vertex;
    mesh->ring_count=mesh->polygons[active].first_ring;
    mesh->polygon_count=active;
}
static bool area_geometry(bytes b,unsigned kind,unsigned extent,map_area_mesh *mesh,
                          map_vertex *scratch,size_t capacity,bool *limited)
{
    int64_t x=0,y=0,area=0;map_vertex first={0},last={0};
    size_t points=0,active=SIZE_MAX,polygon_vertices=0;bool open=false;
    while(b.p<b.end){
        uint64_t cmd;if(!varint(&b,&cmd)||cmd>UINT32_MAX)return false;
        unsigned id=cmd&7,n=cmd>>3;
        if(id==7){
            if(n!=1||!open||points<3)return false;
            area+=(int64_t)last.x*first.y-(int64_t)first.x*last.y;open=false;
            if(!area)continue;
            bool outer=area>0;
            if(outer){active=SIZE_MAX;polygon_vertices=0;}
            if(points>capacity||(!outer&&active==SIZE_MAX)||
               points>mesh->vertex_capacity-mesh->vertex_count||mesh->ring_count==mesh->ring_capacity||
               polygon_vertices+points>capacity||(outer&&mesh->polygon_count==mesh->polygon_capacity)){
                *limited=true;if(!outer)drop_polygon(mesh,active);active=SIZE_MAX;continue;
            }
            if(outer){
                active=mesh->polygon_count++;
                mesh->polygons[active]=(map_polygon){.first_vertex=mesh->vertex_count,.first_ring=mesh->ring_count,.extent=extent,.kind=kind};
                map_polygon *poly=&mesh->polygons[active];
                poly->min_x=poly->max_x=scratch[0].x;poly->min_y=poly->max_y=scratch[0].y;
                for(size_t i=1;i<points;i++){
                    if(scratch[i].x<poly->min_x)poly->min_x=scratch[i].x;
                    if(scratch[i].x>poly->max_x)poly->max_x=scratch[i].x;
                    if(scratch[i].y<poly->min_y)poly->min_y=scratch[i].y;
                    if(scratch[i].y>poly->max_y)poly->max_y=scratch[i].y;
                }
            }
            mesh->rings[mesh->ring_count++]=points;mesh->polygons[active].ring_count++;
            memcpy(mesh->vertices+mesh->vertex_count,scratch,points*sizeof(*scratch));
            mesh->vertex_count+=points;polygon_vertices+=points;
            continue;
        }
        if(!n||(id!=1&&id!=2)||(id==1&&(n!=1||open))||(id==2&&!open)||n>(size_t)(b.end-b.p)/2)return false;
        if(id==1){open=true;area=0;points=0;}
        while(n--){
            uint64_t a,c;if(!varint(&b,&a)||!varint(&b,&c)||a>UINT32_MAX||c>UINT32_MAX)return false;
            x+=(a&1)?-(int64_t)(a>>1)-1:(int64_t)(a>>1);
            y+=(c&1)?-(int64_t)(c>>1)-1:(int64_t)(c>>1);
            if(x<INT16_MIN||x>INT16_MAX||y<INT16_MIN||y>INT16_MAX)return false;
            map_vertex point={x,y};
            if(!points)first=point;else area+=(int64_t)last.x*point.y-(int64_t)point.x*last.y;
            last=point;if(points<capacity)scratch[points]=point;points++;
        }
    }
    return !open;
}
static bool area_feature(bytes b,unsigned fixed_kind,unsigned class_key,const class_value *values,unsigned nvalues,
                         unsigned extent,unsigned wanted_kind,map_area_mesh *mesh,map_vertex *scratch,size_t capacity,bool *limited)
{
    bytes tags={0},geom={0};uint64_t type=0;field f;
    while(b.p<b.end){
        if(!next(&b,&f))return false;
        if(f.number==2&&f.wire==2)tags=f.data;
        else if(f.number==3&&f.wire==0)type=f.integer;
        else if(f.number==4&&f.wire==2)geom=f.data;
    }
    if(type!=3||!geom.p)return true;
    unsigned kind=fixed_kind;
    if(!kind&&tags.p)while(tags.p<tags.end){
        uint64_t key,value;if(!varint(&tags,&key)||!varint(&tags,&value))return false;
        if(key==class_key)for(unsigned i=0;i<nvalues;i++)if(value==values[i].index)kind=values[i].level;
    }
    return kind!=wanted_kind||area_geometry(geom,kind,extent,mesh,scratch,capacity,limited);
}
static bool area_layer(bytes all,unsigned wanted_kind,map_area_mesh *mesh,map_vertex *scratch,size_t capacity,bool *limited)
{
    bytes b=all,name={0};field f;unsigned extent=4096;
    while(b.p<b.end){
        if(!next(&b,&f))return false;
        if(f.number==1&&f.wire==2)name=f.data;
        if(f.number==5&&f.wire==0){if(f.integer<16||f.integer>8192)return false;extent=f.integer;}
    }
    if(!name.p)return true;
    unsigned kind=equal(name,"water")?MAP_AREA_WATER:equal(name,"park")?MAP_AREA_GREEN:equal(name,"building")?MAP_AREA_BUILDING:0;
    if(kind&&kind!=wanted_kind)return true;
    if(!kind&&wanted_kind!=MAP_AREA_GREEN)return true;
    if(!kind&&!equal(name,"landcover")&&!equal(name,"landuse"))return true;
    unsigned key_index=0,class_key=UINT32_MAX,value_index=0,nvalues=0;class_value values[32];b=all;
    if(!kind)while(b.p<b.end){
        if(!next(&b,&f))return false;
        if(f.number==3&&f.wire==2){if(equal(f.data,"class"))class_key=key_index;key_index++;}
        if(f.number==4&&f.wire==2){
            bytes v=f.data;field property;
            while(v.p<v.end){
                if(!next(&v,&property))return false;
                unsigned value=property.number==1&&property.wire==2?green_class(property.data):0;
                if(value){if(nvalues==32)return false;values[nvalues++]=(class_value){value_index,value};}
            }
            value_index++;
        }
    }
    b=all;
    while(b.p<b.end){
        if(!next(&b,&f))return false;
        if(f.number==2&&f.wire==2&&!area_feature(f.data,kind,class_key,values,nvalues,extent,wanted_kind,mesh,scratch,capacity,limited))return false;
    }
    return true;
}
map_vector_result map_vector_decode_areas(const uint8_t *data,size_t length,map_area_mesh *mesh,
                                          map_vertex *scratch,size_t capacity)
{
    if(!data||!mesh||!mesh->polygons||!mesh->vertices||!mesh->rings||!scratch||capacity<3||capacity>UINT16_MAX||
       mesh->ring_capacity>UINT16_MAX||mesh->vertex_capacity>UINT32_MAX)return MAP_VECTOR_INVALID;
    mesh->polygon_count=mesh->vertex_count=mesh->ring_count=0;
    field f;bool limited=false;mesh->natural_limited=false;
    /* Water and green geometry consume capacity before buildings, independent
     * of the source layer order. Entire rings/holes remain atomic. */
    for(unsigned kind=MAP_AREA_WATER;kind<=MAP_AREA_BUILDING;kind++){
        bytes b={data,data+length};
        while(b.p<b.end){
            if(!next(&b,&f)||(f.number==3&&f.wire==2&&!area_layer(f.data,kind,mesh,scratch,capacity,&limited))){
                mesh->polygon_count=mesh->vertex_count=mesh->ring_count=0;return MAP_VECTOR_INVALID;
            }
        }
        if(kind==MAP_AREA_GREEN)mesh->natural_limited=limited;
    }
    return limited?MAP_VECTOR_LIMIT:MAP_VECTOR_OK;
}
