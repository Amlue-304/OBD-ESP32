/* Exercise the actual generated SDK implementation, with only platform/I/O
 * boundaries stubbed. The runner supplies packet_fragmenter_under_test.c. */
#include <assert.h>
#include <stdbool.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#define HCI_TRACE_DEBUG(...) ((void)0)
#define HCI_TRACE_ERROR(...) ((void)0)
#define HCI_TRACE_WARNING(...) ((void)0)
#define HCI_ACL_PREAMBLE_SIZE 4
#define MSG_EVT_MASK 0xff00
#define MSG_SUB_EVT_MASK 0x00ff
#define MSG_STACK_TO_HC_HCI_ACL 0x2100
#define MSG_HC_TO_STACK_HCI_ACL 0x1100
#define MSG_HC_TO_STACK_L2C_SEG_XMIT 0x3100
#define LOCAL_BR_EDR_CONTROLLER_ID 0
#define STREAM_TO_UINT16(v,p) do{v=(uint16_t)((p)[0]|((p)[1]<<8));p+=2;}while(0)
#define UINT16_TO_STREAM(p,v) do{uint16_t n_=(v);*(p)++=n_;*(p)++=n_>>8;}while(0)
#define STREAM_SKIP_UINT16(p) ((p)+=2)
#define osi_free free
#define osi_calloc calloc_one
typedef struct {uint16_t event,len,offset,layer_specific;uint8_t data[];} BT_HDR;
static void *calloc_one(size_t n){void *p=calloc(1,n);assert(p);return p;}
typedef struct {uint16_t(*get_acl_data_size_classic)(void);uint16_t(*get_acl_data_size_ble)(void);} controller_t;
static uint16_t size_ble(void){return 27;}
static const controller_t controller_stub={size_ble,size_ble};
static const controller_t *controller_get_interface(void){return &controller_stub;}
typedef struct {void(*fragmented)(BT_HDR*,bool);void(*reassembled)(BT_HDR*);void(*transmit_finished)(BT_HDR*,bool);} packet_fragmenter_callbacks_t;
typedef struct {void(*init)(const packet_fragmenter_callbacks_t*);void(*cleanup)(void);BT_HDR*(*fragment_current_packet)(void);void(*fragment_and_dispatch)(BT_HDR*);void(*reassemble_and_dispatch)(BT_HDR*);} packet_fragmenter_t;
typedef struct {void *key,*value;} hash_map_t;
static hash_map_t *hash_map_new(unsigned n,void *hash,void *a,void *b,void *c){(void)n;(void)hash;(void)a;(void)b;(void)c;return calloc_one(sizeof(hash_map_t));}
#define hash_function_naive NULL
static void *hash_map_get(hash_map_t *m,void *key){return m->key==key?m->value:NULL;}
static void hash_map_set(hash_map_t *m,void *key,void *value){assert(!m->value);m->key=key;m->value=value;}
static void hash_map_erase(hash_map_t *m,void *key){assert(m->key==key);m->key=m->value=NULL;}
static void hash_map_free(hash_map_t *m){assert(!m->value);free(m);}
#include "packet_fragmenter_under_test.c"
static unsigned delivered;
static void received(BT_HDR *p){assert(p->len==10&&p->offset==0);assert(p->data[8]=='A'&&p->data[9]=='B');delivered++;free(p);}
static void discard(BT_HDR *p,bool all){(void)all;free(p);}
static BT_HDR *acl(uint16_t handle,const uint8_t *data,unsigned n)
{
    BT_HDR *p=calloc_one(sizeof(*p)+4+n);p->event=MSG_HC_TO_STACK_HCI_ACL;p->len=4+n;
    uint8_t *out=p->data;UINT16_TO_STREAM(out,handle);UINT16_TO_STREAM(out,n);memcpy(out,data,n);return p;
}
int main(void)
{
    const packet_fragmenter_t *api=packet_fragmenter_get_interface();
    const packet_fragmenter_callbacks_t cb={discard,received,discard};api->init(&cb);
    const uint8_t start[]={2,0,0x40,0,'A'},last[]={'B'};
    api->reassemble_and_dispatch(acl(2|0x2000,start,sizeof(start)));
    api->reassemble_and_dispatch(acl(2|0x1000,last,sizeof(last)));
#ifdef EXPECT_OLD_GUARD
    assert(delivered==0);free(partial_packets->value);partial_packets->value=NULL;
    puts("Original SDK regression reproduced: a valid one-byte continuation is dropped");
#else
    assert(delivered==1);
    /* Invalid short START and orphan continuation remain rejected. */
    api->reassemble_and_dispatch(acl(2|0x2000,last,sizeof(last)));
    api->reassemble_and_dispatch(acl(2|0x1000,last,sizeof(last)));
    assert(delivered==1&&partial_packets->value==NULL);
    /* A complete frame still follows the unchanged delivery path. */
    const uint8_t complete[]={2,0,0x40,0,'A','B'};
    api->reassemble_and_dispatch(acl(2|0x2000,complete,sizeof(complete)));
    assert(delivered==2);
#endif
    api->cleanup();
#ifndef EXPECT_OLD_GUARD
    puts("Corrected SDK ACL reassembly: short continuation, malformed START/orphan and complete frame checks passed");
#endif
}
