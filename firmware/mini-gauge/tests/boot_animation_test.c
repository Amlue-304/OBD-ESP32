#include "boot_animation.h"
#include "lvgl.h"

#include <assert.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

static uint16_t pixels[466 * 466];
static unsigned draws, completions;
static lv_obj_t *home;

const uint8_t *boot_animation_host_asset(size_t *size)
{
    static uint8_t *bytes;
    static size_t length;
    if(!bytes) {
        FILE *file = fopen("firmware/mini-gauge/main/boot_animation_frames.bin", "rb");
        assert(file);
        assert(fseek(file, 0, SEEK_END) == 0);
        long length_long = ftell(file);
        assert(length_long > 0 && fseek(file, 0, SEEK_SET) == 0);
        length = (size_t)length_long;
        bytes = malloc(length);
        assert(bytes && fread(bytes, 1, length, file) == length);
        fclose(file);
    }
    *size = length;
    return bytes;
}

static void capture(lv_display_t *display, const lv_area_t *area, uint8_t *data)
{
    const uint16_t *source = (const uint16_t *)data;
    for(int y = area->y1; y <= area->y2; y++)
        for(int x = area->x1; x <= area->x2; x++)
            pixels[y * 466 + x] = *source++;
    draws++;
    lv_display_flush_ready(display);
}

static void save_ui(const char *name)
{
    const char *directory = getenv("OBD_TEST_ARTIFACTS");
    if(!directory) return;
    char path[1024];
    snprintf(path, sizeof(path), "%s/%s", directory, name);
    FILE *file = fopen(path, "wb");
    assert(file);
    fprintf(file, "P6\n466 466\n255\n");
    for(unsigned i = 0; i < 466U * 466U; i++) {
        uint16_t color = pixels[i];
        uint8_t rgb[3] = {(uint8_t)(((color >> 11) & 31) * 255 / 31),
                          (uint8_t)(((color >> 5) & 63) * 255 / 63),
                          (uint8_t)((color & 31) * 255 / 31)};
        if(((int)(i % 466) - 233) * ((int)(i % 466) - 233) +
           ((int)(i / 466) - 233) * ((int)(i / 466) - 233) > 233 * 233)
            memset(rgb, 0, sizeof(rgb));
        assert(fwrite(rgb, 1, sizeof(rgb), file) == sizeof(rgb));
    }
    fclose(file);
}

static void assert_logo_centered(void)
{
    long y_total = 0;
    long bright_pixels = 0;
    /* Measure the bright centred wordmark, excluding the outer ring. */
    for(int y = 140; y < 350; y++)
        for(int x = 130; x < 340; x++) {
            uint16_t color = pixels[y * 466 + x];
            unsigned red = ((color >> 11) & 31) * 255 / 31;
            unsigned green = ((color >> 5) & 63) * 255 / 63;
            unsigned blue = (color & 31) * 255 / 31;
            if(red > 140 && green > 140 && blue > 140) {
                y_total += y;
                bright_pixels++;
            }
        }
    assert(bright_pixels > 7000);
    assert(y_total / bright_pixels >= 225 && y_total / bright_pixels <= 241);

    /* Outside the emblem, check the four margins of the luminous outer arcs. */
    int left = 466, right = 0, top = 466, bottom = 0;
    for(int y = 0; y < 466; y++)
        for(int x = 0; x < 466; x++) {
            if(x >= 60 && x < 406 && y >= 85 && y < 385) continue;
            uint16_t color = pixels[y * 466 + x];
            if((color & 31) < 17 || ((color >> 5) & 63) < 18) continue;
            if(x < left) left = x;
            if(x > right) right = x;
            if(y < top) top = y;
            if(y > bottom) bottom = y;
        }
    const int margins[] = {left, 465 - right, top, 465 - bottom};
    for(unsigned i = 0; i < sizeof(margins) / sizeof(margins[0]); i++)
        assert(margins[i] >= 17 && margins[i] <= 26);
}

static void finished(void *context)
{
    lv_obj_t *boot = context;
    completions++;
    lv_screen_load(home);
    lv_obj_delete_async(boot);
}

int main(void)
{
    lv_init();
    lv_display_t *display = lv_display_create(466, 466);
    static uint8_t buffer[466 * 16 * 2];
    lv_display_set_buffers(display, buffer, NULL, sizeof(buffer), LV_DISPLAY_RENDER_MODE_PARTIAL);
    lv_display_set_flush_cb(display, capture);
    lv_obj_t *boot = lv_obj_create(NULL);
    home = lv_obj_create(NULL);
    lv_screen_load(boot);
    assert(boot_animation_start(boot, finished, boot));
    lv_refr_now(NULL);
    assert(draws && lv_obj_get_child_count(boot) == 1);
    save_ui("mini-boot-animation-first.ppm");
    lv_obj_t *image = lv_obj_get_child(boot, 0);
    assert(lv_obj_get_width(image) == 466 && lv_obj_get_height(image) == 466);
    const void *first = lv_image_get_src(image);
    lv_tick_inc(84); lv_timer_handler();
    assert(lv_image_get_src(image) == first && !completions);
    lv_tick_inc(1); lv_timer_handler();
    assert(lv_image_get_src(image) != first && !completions);
    const void *previous = lv_image_get_src(image);
    for(int frame = 2; frame <= 30; frame++) {
        lv_tick_inc(85);
        lv_timer_handler();
        assert(lv_image_get_src(image) != previous);
        previous = lv_image_get_src(image);
        if(frame == 17) save_ui("mini-boot-animation-hand.ppm");
    }
    assert(!completions && lv_screen_active() == boot);
    save_ui("mini-boot-animation-logo.ppm");
    assert_logo_centered();
    lv_tick_inc(1449); lv_timer_handler();
    assert(!completions);
    lv_tick_inc(1); lv_timer_handler();
    assert(completions == 1 && lv_screen_active() == home);
    lv_timer_handler();
    lv_obj_t *reboot = lv_obj_create(NULL);
    lv_screen_load(reboot);
    assert(boot_animation_start(reboot, finished, reboot));
    lv_tick_inc(4000); lv_timer_handler();
    assert(completions == 2 && lv_screen_active() == home);
    lv_timer_handler();
    puts("Four-second full-screen boot animation, 31 frames, replay and Home transition passed");
    return 0;
}
