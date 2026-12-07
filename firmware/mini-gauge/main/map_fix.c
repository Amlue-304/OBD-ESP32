#include "map_fix.h"
#include <math.h>

static uint32_t u32le(const uint8_t *p)
{
    return (uint32_t)p[0] | (uint32_t)p[1] << 8 | (uint32_t)p[2] << 16 | (uint32_t)p[3] << 24;
}
static int32_t i32le(const uint8_t *p)
{
    uint32_t u = u32le(p);
    return u <= INT32_MAX ? (int32_t)u : (int32_t)((int64_t)u - 4294967296LL);
}
bool map_fix_decode(map_fix *out, const uint8_t *data, size_t length, int64_t now_ms)
{
    if (!out || !data || now_ms < 0 || !((length==12&&data[0]==1&&data[1]==0)||(length==20&&data[0]==2&&(data[1]&~7)==0))) return false;
    int32_t lat = i32le(data + 2), lon = i32le(data + 6);
    uint16_t heading = (uint16_t)data[10] | (uint16_t)data[11] << 8;
    bool v2=data[0]==2;
    if (lat < -850000000 || lat > 850000000 || lon < -1800000000 || lon > 1800000000 ||
        (heading > (v2?35999:359) && heading != UINT16_MAX)) return false;
    *out = (map_fix){.latitude_e7=lat,.longitude_e7=lon,.heading_deg=heading,.received_ms=now_ms,.valid=true,.version=data[0],
        .heading_cdeg=heading==UINT16_MAX?UINT16_MAX:heading*100,.speed_cm_s=UINT16_MAX,.accuracy_cm=UINT16_MAX};
    if(v2){
        uint16_t speed=(uint16_t)data[12]|(uint16_t)data[13]<<8;
        uint16_t accuracy=(uint16_t)data[14]|(uint16_t)data[15]<<8;
        uint16_t age=(uint16_t)data[16]|(uint16_t)data[17]<<8;
        out->sequence=(uint16_t)data[18]|(uint16_t)data[19]<<8;
        out->valid=(data[1]&1)!=0;out->source_age_ms=age;
        out->heading_cdeg=(data[1]&2)?heading:UINT16_MAX;
        out->heading_deg=out->heading_cdeg==UINT16_MAX?UINT16_MAX:(out->heading_cdeg+50)/100%360;
        out->speed_cm_s=(data[1]&4)?speed:UINT16_MAX;out->accuracy_cm=accuracy;
        if(out->valid&&(age>=3000||accuracy==UINT16_MAX||accuracy>5000||
            ((data[1]&2)&&heading==UINT16_MAX)||((data[1]&4)&&(speed==UINT16_MAX||speed>10000))))return false;
    }
    return true;
}
bool map_fix_decode_matched(map_fix *out,const uint8_t *data,size_t length,int64_t now_ms)
{
    if(!out||!data||length!=32||data[0]!=82||data[1]!=MAP_FIX_MATCHED_COMMAND)return false;
    map_fix fix;
    if(!map_fix_decode(&fix,data+2,20,now_ms)||!fix.valid||fix.accuracy_cm>2500||
       fix.speed_cm_s==UINT16_MAX)return false;
    int32_t lat=i32le(data+22),lon=i32le(data+26);
    uint16_t heading=(uint16_t)data[30]|(uint16_t)data[31]<<8;
    if(lat< -850000000||lat>850000000||lon< -1800000000||lon>1800000000||heading>=36000)return false;
    double dy=(lat-(double)fix.latitude_e7)*.011132;
    double dx=remainder(lon-(double)fix.longitude_e7,3600000000.)*.011132*cos(fix.latitude_e7*1.745329252e-9);
    if(hypot(dx,dy)>22)return false;
    fix.road_latitude_e7=lat;fix.road_longitude_e7=lon;fix.road_heading_cdeg=heading;fix.road_matched=true;
    *out=fix;
    return true;
}
int64_t map_fix_age_ms(const map_fix *fix,int64_t now_ms)
{
    if(!fix||!fix->valid||now_ms<fix->received_ms)return INT64_MAX;
    return now_ms-fix->received_ms+(fix->version==2?fix->source_age_ms:0);
}
bool map_fix_fresh(const map_fix *fix, int64_t now_ms)
{
    return map_fix_age_ms(fix,now_ms)<(fix&&fix->version==2?3000:10000);
}
bool map_fix_display_visible(const map_fix *fix,int64_t now_ms,bool connected)
{
    /* Low-speed, accurate last samples can be held longer while the link
     * remains alive. This is explicitly a grey last-position display. */
    bool low_speed=connected&&fix&&fix->version==2&&fix->speed_cm_s<=80&&fix->accuracy_cm<=2500;
    return map_fix_age_ms(fix,now_ms)<(low_speed?120000:60000);
}
bool map_fix_accept(map_fix *latest,const map_fix *incoming)
{
    if(!latest||!incoming)return false;
    if(latest->received_ms&&incoming->received_ms<latest->received_ms)return false;
    if(latest->version==2&&incoming->version==2){
        uint16_t delta=incoming->sequence-latest->sequence;
        if(delta>=32768||(delta==0&&incoming->valid))return false;
    }else if(latest->valid&&incoming->version==1&&latest->version==1&&
        latest->latitude_e7==incoming->latitude_e7&&latest->longitude_e7==incoming->longitude_e7&&latest->heading_deg==incoming->heading_deg)return false;
    *latest=*incoming;return true;
}
bool map_fix_tokyo_pixel(const map_fix *fix, int *x, int *y)
{
    if (!fix || !fix->valid || !x || !y) return false;
    const double pi = 3.14159265358979323846, n = 16384.0;
    double lat = fix->latitude_e7 / 10000000.0, lon = fix->longitude_e7 / 10000000.0;
    double center_y = (1.0 - asinh(tan(35.681236 * pi / 180.0)) / pi) * n / 2.0;
    double ytile = (1.0 - asinh(tan(lat * pi / 180.0)) / pi) * n / 2.0;
    double center_x = (139.767125 + 180.0) / 360.0 * n;
    double xtile = (lon + 180.0) / 360.0 * n;
    double px = (xtile - center_x) / 0.5 * 466.0 + 233.0;
    double py = (ytile - center_y) / 0.5 * 466.0 + 233.0;
    if (px < 0 || px >= 466 || py < 0 || py >= 466 || (px-233)*(px-233)+(py-233)*(py-233) > 200*200) return false;
    *x = (int)lround(px); *y = (int)lround(py); return true;
}
