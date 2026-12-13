#include "obd_adapter.h"
#include <string.h>

/* Vgate vLinker MC/FS BLE: E7810A71-73AE-499D-8C15-FAA9AEF0C3F2 */
static const uint8_t VLINKER_SERVICE[16]={0xf2,0xc3,0xf0,0xae,0xa9,0xfa,0x15,0x8c,0x9d,0x49,0xae,0x73,0x71,0x0a,0x81,0xe7};
/* Nordic UART 6E400001-B5A3-F393-E0A9-E50E24DCCA9E */
static const uint8_t NUS_SERVICE[16]={0x9e,0xca,0xdc,0x24,0x0e,0xe5,0xa9,0xe0,0x93,0xf3,0xa3,0xb5,0x01,0x00,0x40,0x6e};
/* Microchip transparent UART 49535343-FE7D-4AE5-8FA9-9FAFD205E455 */
static const uint8_t MCHP_SERVICE[16]={0x55,0xe4,0x05,0xd2,0xaf,0x9f,0xa9,0x8f,0xe5,0x4a,0x7d,0xfe,0x43,0x53,0x53,0x49};

static char upper(char c){return c>='a'&&c<='z'?(char)(c-'a'+'A'):c;}
static bool contains(const char *text,const char *word)
{
    size_t n=strlen(text),m=strlen(word);
    for(size_t i=0;i+m<=n;i++){
        size_t j=0;while(j<m&&upper(text[i+j])==word[j])j++;
        if(j==m)return true;
    }
    return false;
}
obd_adapter_rank obd_adapter_rank_name(const char *name,bool *cx)
{
    static const char *const words[]={"OBD","ELM","VLINK","V-LINK","VGATE","ICAR","VEEPEAK","KONNWEI",
                                      "CARISTA","LELINK","BAFX","KIWI","VIECAR","THINKCAR","CARLY"};
    if(cx)*cx=false;
    if(!name||!*name)return OBD_ADAPTER_NONE;
    if(contains(name,"OBDLINK CX")){if(cx)*cx=true;return OBD_ADAPTER_CX;}
    for(unsigned i=0;i<sizeof(words)/sizeof(words[0]);i++)if(contains(name,words[i]))return OBD_ADAPTER_NAME;
    return OBD_ADAPTER_NONE;
}
static bool advertised_service(uint16_t uuid)
{return uuid==0xfff0||uuid==0xffe0||uuid==0x18f0;}
static bool advertised_service128(const uint8_t *uuid)
{return !memcmp(uuid,VLINKER_SERVICE,16);}
void obd_adapter_parse_adv(const uint8_t *data,size_t length,obd_adapter_adv *out)
{
    if(!out)return;
    memset(out,0,sizeof(*out));
    bool have_complete=false,service=false;
    size_t i=0;
    while(data&&i<length){
        uint8_t field=data[i];
        if(field==0)break;                       /* padding */
        if(i+1+field>length)break;               /* truncated */
        uint8_t type=data[i+1];const uint8_t *value=data+i+2;size_t size=field-1;
        if((type==0x09||(type==0x08&&!have_complete))){
            size_t n=0;
            for(size_t k=0;k<size&&n<OBD_ADAPTER_NAME_MAX;k++)
                out->name[n++]=value[k]>=0x20&&value[k]<0x7f?(char)value[k]:'?';
            out->name[n]=0;if(type==0x09)have_complete=true;
        }else if(type==0x02||type==0x03){
            for(size_t k=0;k+1<size;k+=2)if(advertised_service((uint16_t)(value[k]|value[k+1]<<8)))service=true;
        }else if(type==0x06||type==0x07){
            for(size_t k=0;k+16<=size;k+=16)if(advertised_service128(value+k))service=true;
        }
        i+=1+field;
    }
    out->rank=obd_adapter_rank_name(out->name,&out->cx);
    if(out->rank==OBD_ADAPTER_NONE&&service)out->rank=OBD_ADAPTER_SERVICE;
}
int obd_adapter_service_priority(const obd_uuid *s)
{
    if(!s)return 0;
    if(s->len==2){
        switch(s->uuid16){
        case 0xfff0:return 1;  /* OBDLink CX, Vgate, most ELM327 BLE clones */
        case 0xffe0:return 2;  /* HM-10 style modules used by many clones */
        case 0x18f0:return 3;  /* Vgate iCar Pro / Konnwei */
        default:break;
        }
        /* Bluetooth SIG services and member UUIDs are never the serial port. */
        if(s->uuid16>=0x1800&&s->uuid16<=0x18ff)return 0;
        if(s->uuid16>=0xfd00&&s->uuid16<=0xfeff)return 0;
        return 9;
    }
    if(s->len==16){
        if(!memcmp(s->uuid128,VLINKER_SERVICE,16))return 2;
        if(!memcmp(s->uuid128,NUS_SERVICE,16)||!memcmp(s->uuid128,MCHP_SERVICE,16))return 4;
        return 9;
    }
    return 9;
}
static int find16(const obd_gatt_char *c,unsigned n,uint16_t uuid,uint8_t needs)
{
    for(unsigned i=0;i<n;i++)if(c[i].uuid.len==2&&c[i].uuid.uuid16==uuid&&(c[i].properties&needs))return (int)i;
    return -1;
}
#define NOTIFIES (OBD_PROP_NOTIFY|OBD_PROP_INDICATE)
#define WRITES (OBD_PROP_WRITE|OBD_PROP_WRITE_NR)
bool obd_adapter_choose(const obd_uuid *service,const obd_gatt_char *c,unsigned n,obd_gatt_choice *out)
{
    if(!c||!out||!n)return false;
    int notify=-1,write=-1;
    if(service&&service->len==2){
        /* Known pairs first: FFF1/FFF2, FFE1 (both directions), 2AF0/2AF1. */
        static const uint16_t pairs[][3]={{0xfff0,0xfff1,0xfff2},{0xffe0,0xffe1,0xffe1},{0x18f0,0x2af0,0x2af1}};
        for(unsigned i=0;i<sizeof(pairs)/sizeof(pairs[0]);i++)if(service->uuid16==pairs[i][0]){
            notify=find16(c,n,pairs[i][1],NOTIFIES);write=find16(c,n,pairs[i][2],WRITES);
            if(notify<0||write<0)notify=write=-1;
        }
    }
    if(notify<0){
        for(unsigned i=0;i<n&&notify<0;i++)if(c[i].properties&OBD_PROP_NOTIFY)notify=(int)i;
        for(unsigned i=0;i<n&&notify<0;i++)if(c[i].properties&OBD_PROP_INDICATE)notify=(int)i;
        if(notify<0)return false;
        /* A separate write characteristic is the usual layout; else write where we listen. */
        for(unsigned i=0;i<n&&write<0;i++)if((int)i!=notify&&(c[i].properties&OBD_PROP_WRITE))write=(int)i;
        for(unsigned i=0;i<n&&write<0;i++)if((int)i!=notify&&(c[i].properties&OBD_PROP_WRITE_NR))write=(int)i;
        if(write<0&&(c[notify].properties&WRITES))write=notify;
        if(write<0)return false;
    }
    out->notify=notify;out->write=write;
    out->write_response=(c[write].properties&OBD_PROP_WRITE)!=0;
    out->indicate=!(c[notify].properties&OBD_PROP_NOTIFY);
    return true;
}
