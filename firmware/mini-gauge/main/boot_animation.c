#include "boot_animation.h"
#include "src/misc/cache/instance/lv_image_cache.h"

#include <stddef.h>
#include <stdint.h>
#include <stdlib.h>
#include <string.h>
#include <zlib.h>

#ifdef ESP_PLATFORM
#include "esp_heap_caps.h"
#include "esp_log.h"
#include "esp_timer.h"
#endif

#define MAX_FRAMES 32
#define HEADER_BYTES (16 + MAX_FRAMES * 2 + MAX_FRAMES * 4)
#define PALETTE_BYTES (256 * 4)
#define DISPLAY_SIZE 466U

#ifdef ESP_PLATFORM
extern const uint8_t boot_frames_start[] asm("_binary_boot_animation_frames_bin_start");
extern const uint8_t boot_frames_end[] asm("_binary_boot_animation_frames_bin_end");
static const uint8_t *asset_data(size_t *size)
{
    *size = (size_t)(boot_frames_end - boot_frames_start);
    return boot_frames_start;
}
#else
extern const uint8_t *boot_animation_host_asset(size_t *size);
static const uint8_t *asset_data(size_t *size)
{
    return boot_animation_host_asset(size);
}
#endif

typedef struct {
    lv_obj_t *image;
    lv_timer_t *timer;
    lv_image_dsc_t images[2];
    uint8_t *buffers[2];
    const uint8_t *compressed[MAX_FRAMES];
    uint32_t compressed_size[MAX_FRAMES];
    size_t decoded_size;
    uint16_t duration[MAX_FRAMES];
    uint16_t count;
    uint16_t current;
    uint8_t active_buffer;
    uint32_t started_ms;
    unsigned skipped;
#ifdef ESP_PLATFORM
    uint32_t max_decode_us;
#endif
    void (*done)(void *);
    void *context;
} boot_player;

static boot_player player;

static uint16_t u16(const uint8_t *bytes)
{
    return (uint16_t)bytes[0] | ((uint16_t)bytes[1] << 8);
}

static uint32_t u32(const uint8_t *bytes)
{
    return (uint32_t)bytes[0] | ((uint32_t)bytes[1] << 8) |
           ((uint32_t)bytes[2] << 16) | ((uint32_t)bytes[3] << 24);
}

static uint8_t *frame_buffer(size_t size)
{
#ifdef ESP_PLATFORM
    return heap_caps_malloc(size, MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT);
#else
    return malloc(size);
#endif
}

static bool decode_frame(boot_player *state, unsigned frame, unsigned slot)
{
#ifdef ESP_PLATFORM
    int64_t started = esp_timer_get_time();
#endif
    uLongf output = state->decoded_size;
    int result = uncompress(state->buffers[slot], &output,
                            state->compressed[frame], state->compressed_size[frame]);
#ifdef ESP_PLATFORM
    uint32_t elapsed = (uint32_t)(esp_timer_get_time() - started);
    if(elapsed > state->max_decode_us) state->max_decode_us = elapsed;
#endif
    return result == Z_OK && output == state->decoded_size;
}

static void image_deleted(lv_event_t *event)
{
    (void)event;
    if(player.timer) lv_timer_delete(player.timer);
    for(unsigned slot = 0; slot < 2; slot++) {
        lv_image_cache_drop(&player.images[slot]);
        free(player.buffers[slot]);
    }
    memset(&player, 0, sizeof(player));
}

static void finish(boot_player *state)
{
    lv_timer_delete(state->timer);
    state->timer = NULL;
#ifdef ESP_PLATFORM
    ESP_LOGI("boot_animation", "finished in %lu ms, max inflate %lu us, skipped %u frames",
             (unsigned long)(lv_tick_get() - state->started_ms),
             (unsigned long)state->max_decode_us, state->skipped);
#endif
    void (*done)(void *) = state->done;
    void *context = state->context;
    if(done) done(context);
}

static void advance(lv_timer_t *timer)
{
    boot_player *state = lv_timer_get_user_data(timer);
    uint32_t elapsed = lv_tick_get() - state->started_ms;
    uint32_t end = 0;
    unsigned next = 0;
    for(; next < state->count; next++) {
        end += state->duration[next];
        if(elapsed < end) break;
    }
    if(next == state->count) {
        finish(state);
        return;
    }
    if(next != state->current) {
        unsigned slot = state->active_buffer ^ 1U;
        lv_image_cache_drop(&state->images[slot]);
        if(!decode_frame(state, next, slot)) {
#ifdef ESP_PLATFORM
            ESP_LOGE("boot_animation", "frame %u decompression failed", next);
#endif
            finish(state);
            return;
        }
        if(next > state->current + 1) state->skipped += next - state->current - 1;
        unsigned previous = state->active_buffer;
        state->active_buffer = (uint8_t)slot;
        state->current = (uint16_t)next;
        lv_image_set_src(state->image, &state->images[slot]);
        lv_image_cache_drop(&state->images[previous]);
    }
    lv_timer_set_period(timer, end - elapsed);
    lv_timer_reset(timer);
}

bool boot_animation_start(lv_obj_t *screen, void (*done)(void *), void *context)
{
    if(!screen || player.image || player.timer) return false;
    size_t bytes = 0;
    const uint8_t *data = asset_data(&bytes);
    if(!data || bytes < HEADER_BYTES || memcmp(data, "BANI", 4) || u16(data + 4) != 2) return false;
    uint16_t width = u16(data + 6), height = u16(data + 8);
    uint16_t stride = u16(data + 10), count = u16(data + 12);
    if(!width || !height || width > DISPLAY_SIZE || height > DISPLAY_SIZE ||
       stride < width || stride > DISPLAY_SIZE + 3 || !count || count > MAX_FRAMES) return false;

    memset(&player, 0, sizeof(player));
    player.count = count;
    player.done = done;
    player.context = context;
    player.decoded_size = PALETTE_BYTES + (size_t)stride * height;
    size_t offset = HEADER_BYTES;
    for(unsigned i = 0; i < count; i++) {
        uint16_t duration = u16(data + 16 + i * 2);
        uint32_t length = u32(data + 16 + MAX_FRAMES * 2 + i * 4);
        if(duration < 10 || duration > 10000 || !length || length > bytes - offset) return false;
        player.duration[i] = duration;
        player.compressed[i] = data + offset;
        player.compressed_size[i] = length;
        offset += length;
    }
    if(offset != bytes) return false;
    for(unsigned slot = 0; slot < 2; slot++) {
        player.buffers[slot] = frame_buffer(player.decoded_size);
        if(!player.buffers[slot]) {
#ifdef ESP_PLATFORM
            ESP_LOGE("boot_animation", "PSRAM frame buffer allocation failed");
#endif
            free(player.buffers[0]);
            free(player.buffers[1]);
            memset(&player, 0, sizeof(player));
            return false;
        }
        player.images[slot] = (lv_image_dsc_t){
            .header = {.magic = LV_IMAGE_HEADER_MAGIC, .cf = LV_COLOR_FORMAT_I8,
                       .flags = LV_IMAGE_FLAGS_MODIFIABLE,
                       .w = width, .h = height, .stride = stride},
            .data_size = player.decoded_size,
            .data = player.buffers[slot],
        };
    }
    if(!decode_frame(&player, 0, 0)) {
#ifdef ESP_PLATFORM
        ESP_LOGE("boot_animation", "first frame decompression failed");
#endif
        free(player.buffers[0]);
        free(player.buffers[1]);
        memset(&player, 0, sizeof(player));
        return false;
    }
    lv_obj_clean(screen);
    lv_obj_set_style_bg_color(screen, lv_color_hex(0x01091a), 0);
    lv_obj_set_style_bg_opa(screen, LV_OPA_COVER, 0);
    player.image = lv_image_create(screen);
    if(!player.image) {
        free(player.buffers[0]);
        free(player.buffers[1]);
        memset(&player, 0, sizeof(player));
        return false;
    }
    lv_obj_add_event_cb(player.image, image_deleted, LV_EVENT_DELETE, NULL);
    lv_image_set_src(player.image, &player.images[0]);
    lv_obj_center(player.image);
    lv_obj_remove_flag(player.image, LV_OBJ_FLAG_CLICKABLE | LV_OBJ_FLAG_SCROLLABLE);
    player.started_ms = lv_tick_get();
    player.timer = lv_timer_create(advance, player.duration[0], &player);
    if(!player.timer) {
        lv_obj_delete(player.image);
        return false;
    }
    return true;
}
