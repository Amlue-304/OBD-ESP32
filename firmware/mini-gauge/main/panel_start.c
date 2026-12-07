/* SPDX-License-Identifier: Apache-2.0
 * Board pin mapping and panel sequence adapted from Waveshare's 1.75C BSP:
 * https://github.com/waveshareteam/Waveshare-ESP32-components
 * See third_party/WAVESHARE_BSP_LICENSE. Changes: brightness zero and no DISPON
 * until the application has written its complete first frame. */
#include "panel_start.h"
#include "bsp/esp-bsp.h"
#include "bsp/display.h"
#include "driver/spi_master.h"
#include "esp_lcd_co5300.h"
#include "esp_lcd_panel_io_additions.h"

static const co5300_lcd_init_cmd_t dark_init[] = {
    {0xFE,(uint8_t[]){0x20},1,0},
    {0x19,(uint8_t[]){0x10},1,0},
    {0x1C,(uint8_t[]){0xA0},1,0},
    {0xFE,(uint8_t[]){0x00},1,0},
    {0xC4,(uint8_t[]){0x80},1,0},
    {0x3A,(uint8_t[]){0x55},1,0},
    {0x35,(uint8_t[]){0x00},1,0},
    {0x53,(uint8_t[]){0x20},1,0},
    {0x51,(uint8_t[]){0x00},1,0},
    {0x63,(uint8_t[]){0xFF},1,0},
    {0x2A,(uint8_t[]){0x00,0x06,0x01,0xD7},4,0},
    {0x2B,(uint8_t[]){0x00,0x00,0x01,0xD1},4,600},
    {0x11,NULL,0,600},
};
esp_err_t gauge_panel_start(esp_lcd_panel_handle_t *panel,esp_lcd_panel_io_handle_t *io)
{
    spi_bus_config_t bus=CO5300_PANEL_BUS_QSPI_CONFIG(BSP_LCD_PCLK,BSP_LCD_DATA0,
        BSP_LCD_DATA1,BSP_LCD_DATA2,BSP_LCD_DATA3,BSP_LCD_H_RES*BSP_LCD_V_RES*2);
    esp_err_t rc=spi_bus_initialize(BSP_LCD_SPI_NUM,&bus,SPI_DMA_CH_AUTO);
    if(rc!=ESP_OK)return rc;
    esp_lcd_panel_io_spi_config_t cfg=CO5300_PANEL_IO_QSPI_CONFIG(BSP_LCD_CS,NULL,NULL);
    cfg.trans_queue_depth=CONFIG_BSP_LCD_TRANS_QUEUE_DEPTH;
    rc=esp_lcd_new_panel_io_spi((esp_lcd_spi_bus_handle_t)BSP_LCD_SPI_NUM,&cfg,io);
    if(rc!=ESP_OK)return rc;
    co5300_vendor_config_t vendor={.init_cmds=dark_init,.init_cmds_size=sizeof(dark_init)/sizeof(dark_init[0]),.flags={.use_qspi_interface=1}};
    esp_lcd_panel_dev_config_t config={.reset_gpio_num=BSP_LCD_RST,.rgb_ele_order=LCD_RGB_ELEMENT_ORDER_RGB,
        .bits_per_pixel=BSP_LCD_BITS_PER_PIXEL,.vendor_config=&vendor};
    rc=esp_lcd_new_panel_co5300(*io,&config,panel);if(rc!=ESP_OK)return rc;
    rc=esp_lcd_panel_set_gap(*panel,6,0);if(rc!=ESP_OK)return rc;
    rc=esp_lcd_panel_reset(*panel);if(rc!=ESP_OK)return rc;
    return esp_lcd_panel_init(*panel);
}
