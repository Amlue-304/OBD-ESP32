#pragma once
#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>
#include <setjmp.h>
#include <string.h>
#include "nvs.h"
#define ESP_ERR_INVALID_STATE 1
static void device_test_log(const char *tag, const char *format, ...){(void)tag;(void)format;}
#define ESP_LOGI(...) device_test_log(__VA_ARGS__)
#define ESP_LOGW(...) device_test_log(__VA_ARGS__)
#define GPIO_NUM_0 0
#define GPIO_MODE_INPUT 0
#define GPIO_PULLUP_ENABLE 1
#define I2C_ADDR_BIT_LEN_7 0
#define pdTRUE 1
#define pdPASS 1
#define portMAX_DELAY 0xffffffff
#define pdMS_TO_TICKS(x) (x)
typedef void *i2c_master_dev_handle_t;
typedef void *i2c_master_bus_handle_t;
typedef void *esp_codec_dev_handle_t;
typedef void *TaskHandle_t;
typedef struct {int dev_addr_length,device_address,scl_speed_hz;} i2c_device_config_t;
typedef struct {uint64_t pin_bit_mask;int mode,pull_up_en;} gpio_config_t;
typedef struct {int sample_rate,channel,bits_per_sample;} esp_codec_dev_sample_info_t;
static uint8_t registers[256], saved[6] = {[2] = UINT8_MAX, [4] = UINT8_MAX, [5] = UINT8_MAX};
static bool pmu_fail, ignore_charge_write;
static bool storage_fail, panel_on = true, panel_fail, codec_fail;
static int hw_brightness, writes, notices, pcm_bytes, codec_volume;
static bool codec_mute=true;
static int64_t fake_ms;
static jmp_buf audio_exit;
static int nvs_open(const char *name,int mode,nvs_handle_t *h){(void)name;(void)mode;*h=1;return storage_fail;}
static int key_index(const char *key)
{
    if (!strcmp(key, "volume")) return 0;
    if (!strcmp(key, "mute")) return 1;
    if (!strcmp(key, "car_usb")) return 2;
    if (!strcmp(key, "usb_shutdown")) return 3;
    if (!strcmp(key, "charge_target")) return 4;
    return 5; /* idle_shutdown */
}
static int nvs_get_u8(nvs_handle_t h,const char *key,uint8_t *value){(void)h;*value=saved[key_index(key)];return *value==UINT8_MAX?1:0;}
static int nvs_set_u8(nvs_handle_t h,const char *key,uint8_t value){(void)h;saved[key_index(key)]=value;return 0;}
static int nvs_commit(nvs_handle_t h){(void)h;return storage_fail;}
static void nvs_close(nvs_handle_t h){(void)h;}
static int64_t esp_timer_get_time(void){return fake_ms*1000;}
static int gpio_config(const gpio_config_t *c){(void)c;return 0;}
static int gpio_get_level(int pin){(void)pin;return 1;}
static i2c_master_bus_handle_t bsp_i2c_get_handle(void){return (void*)1;}
static int i2c_master_bus_add_device(void*b,const i2c_device_config_t*c,void**p){(void)b;(void)c;*p=(void*)1;return 0;}
static int i2c_master_bus_rm_device(void*p){(void)p;return 0;}
static int i2c_master_transmit_receive(void*p,const uint8_t*r,size_t rn,uint8_t*out,size_t n,int timeout){(void)p;(void)rn;(void)timeout;if(pmu_fail)return 1;memcpy(out,registers+*r,n);return 0;}
static int i2c_master_transmit(void*p,const uint8_t*d,size_t n,int timeout){(void)p;(void)n;(void)timeout;if(pmu_fail)return 1;if((d[0]==0x64||d[0]==0x18)&&ignore_charge_write)return 0;if(d[0]==0x49)registers[d[0]]&=~d[1];else registers[d[0]]=d[1];return 0;}
int gauge_display_brightness_set(int value){hw_brightness=value;return 0;}
bool gauge_display_power(bool on){if(panel_fail)return false;panel_on=on;return true;}
static int xTaskCreate(void(*fn)(void*),const char*name,int size,void*arg,int priority,void**task){(void)fn;(void)name;(void)size;(void)arg;(void)priority;*task=(void*)1;return 1;}
static void xTaskNotifyGive(void*task){(void)task;}
static int ulTaskNotifyTake(int clear,unsigned timeout){(void)clear;(void)timeout;if(notices++)longjmp(audio_exit,1);return 1;}
static void *bsp_audio_codec_speaker_init(void){return codec_fail?NULL:(void*)1;}
static int esp_codec_dev_open(void*p,esp_codec_dev_sample_info_t*f){(void)p;(void)f;return 0;}
static int esp_codec_dev_set_out_vol(void*p,int v){(void)p;codec_volume=v;return 0;}
static int esp_codec_dev_set_out_mute(void*p,bool mute){(void)p;codec_mute=mute;return 0;}
static int esp_codec_dev_write(void*p,const void*d,int size){(void)p;(void)d;writes++;pcm_bytes+=size;return 0;}
static int esp_codec_dev_close(void*p){(void)p;return 0;}
#define MALLOC_CAP_INTERNAL 0
static size_t heap_caps_get_free_size(int caps){(void)caps;return 50000;}
