#include "display_setup.h"
#include "panel_start.h"
#include "dashboard_ui.h"
#include "esp_lcd_co5300.h"
#include "freertos/FreeRTOS.h"
#include "freertos/semphr.h"
#include "bsp/esp-bsp.h"
#include "bsp/display.h"
#include "bsp/touch.h"
#include "esp_lv_adapter.h"
#include "esp_log.h"
#include "esp_lcd_panel_io.h"
#include "esp_lcd_panel_ops.h"
#ifdef OBD_DESK_BENCH
#include "esp_timer.h"
#include <stdatomic.h>
#endif

static esp_lcd_panel_handle_t display_panel;
static lv_indev_t *display_touch;
#ifdef OBD_DESK_BENCH
static _Atomic uint32_t bench_flush_us;
static bool IRAM_ATTR bench_color_done(esp_lcd_panel_io_handle_t io,
                                      esp_lcd_panel_io_event_data_t *event, void *context)
{
    (void)io;
    (void)event;
    lv_display_t *display=context;
    if (lv_display_flush_is_last(display))
        atomic_store_explicit(&bench_flush_us,(uint32_t)esp_timer_get_time(),memory_order_relaxed);
    return esp_lv_adapter_display_notify_color_trans_done_from_isr(display);
}
uint32_t gauge_display_last_flush_us(void)
{return atomic_load_explicit(&bench_flush_us,memory_order_relaxed);}
#endif
lv_indev_t *gauge_display_touch(void){return display_touch;}
bool gauge_display_power(bool on)
{
    return display_panel && esp_lcd_panel_disp_on_off(display_panel, on) == ESP_OK;
}

int gauge_display_brightness_set(int percent)
{
    return display_panel?esp_lcd_panel_co5300_set_brightness(display_panel,percent):ESP_ERR_INVALID_STATE;
}

static SemaphoreHandle_t boot_frame_ready;
static bool boot_visible;
static void reveal_boot(lv_event_t *event)
{
    lv_display_t *display=lv_event_get_target(event);
    /* This callback runs on the LVGL task, after a full black frame. The
     * synchronous panel command waits for its final queued DMA transfer. */
    boot_visible=gauge_display_power(true)&&gauge_display_brightness_set(20)==ESP_OK;
    lv_display_remove_event_cb_with_user_data(display,reveal_boot,NULL);
    xSemaphoreGive(boot_frame_ready);
}

/* CO5300 updates require even boundaries. Same alignment as Waveshare BSP. */
static void align_update(lv_event_t *event)
{
    lv_area_t *area = lv_event_get_param(event);
    area->x1 &= ~1; area->y1 &= ~1;
    area->x2 |= 1;  area->y2 |= 1;
}
lv_display_t *gauge_display_start(void)
{
    esp_lv_adapter_config_t adapter_config = ESP_LV_ADAPTER_DEFAULT_CONFIG();
    if (esp_lv_adapter_init(&adapter_config) != ESP_OK) return NULL;
    esp_lcd_panel_handle_t panel;
    esp_lcd_panel_io_handle_t io;
    if (gauge_panel_start(&panel,&io) != ESP_OK) return NULL;
#ifdef OBD_DESK_BENCH
    if (esp_lv_adapter_set_default_display_idf_callback_registration_enabled(false)!=ESP_OK) return NULL;
#endif
    display_panel = panel;
    /* Internal DMA-capable buffers are reserved at startup. This avoids
     * transient large SPI bounce-buffer allocations after Wi-Fi starts. */
    esp_lv_adapter_display_config_t display_config = {
        .panel = panel, .panel_io = io,
        .profile = {
            .interface = ESP_LV_ADAPTER_PANEL_IF_OTHER,
            .rotation = ESP_LV_ADAPTER_ROTATE_0,
            .hor_res = BSP_LCD_H_RES, .ver_res = BSP_LCD_V_RES,
            .buffer_height = 16, .use_psram = false,
            .enable_ppa_accel = false, .require_double_buffer = true,
        },
        .tear_avoid_mode = ESP_LV_ADAPTER_TEAR_AVOID_MODE_NONE,
    };
    lv_display_t *display = esp_lv_adapter_register_display(&display_config);
    if (!display) return NULL;
#ifdef OBD_DESK_BENCH
    const esp_lcd_panel_io_callbacks_t callbacks={.on_color_trans_done=bench_color_done};
    if (esp_lcd_panel_io_register_event_callbacks(io,&callbacks,display)!=ESP_OK) return NULL;
#endif
    lv_display_add_event_cb(display, align_update, LV_EVENT_INVALIDATE_AREA, NULL);
    boot_ui_create(lv_screen_active());
    boot_frame_ready=xSemaphoreCreateBinary();if(!boot_frame_ready)return NULL;
    lv_display_add_event_cb(display,reveal_boot,LV_EVENT_REFR_READY,NULL);
    if(esp_lv_adapter_start()!=ESP_OK)return NULL;
    bool ready=xSemaphoreTake(boot_frame_ready,pdMS_TO_TICKS(2000))==pdTRUE;
    if(!ready){
        esp_lv_adapter_lock(-1);lv_display_remove_event_cb_with_user_data(display,reveal_boot,NULL);esp_lv_adapter_unlock();
    }
    vSemaphoreDelete(boot_frame_ready);boot_frame_ready=NULL;
    if(!ready||!boot_visible)return NULL;
    ESP_LOGI("gauge_display","Black boot marker visible");
    bsp_display_cfg_t touch_config = { .touch_flags = { .swap_xy = 0, .mirror_x = 1, .mirror_y = 1 } };
    esp_lcd_touch_handle_t touch;
    if (bsp_touch_new(&touch_config, &touch) != ESP_OK) return NULL;
    esp_lv_adapter_touch_config_t input_config = ESP_LV_ADAPTER_TOUCH_DEFAULT_CONFIG(display, touch);
    if(esp_lv_adapter_lock(-1)!=ESP_OK)return NULL;
    lv_indev_t *input=esp_lv_adapter_register_touch(&input_config);
    display_touch=input;
    esp_lv_adapter_unlock();
    if(!input)return NULL;
    ESP_LOGI("gauge_display", "Display started with internal DMA buffers");
    return display;
}
