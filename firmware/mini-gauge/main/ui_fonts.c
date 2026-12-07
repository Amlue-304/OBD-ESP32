#include "ui_fonts.h"

#define FONT(size) LV_FONT_DECLARE(mini_ui_cjk_##size);
FONT(12) FONT(14) FONT(16) FONT(18) FONT(20) FONT(24) FONT(26)
#undef FONT

const lv_font_t *ui_font(const lv_font_t *latin)
{
    static const lv_font_t *const latin_fonts[]={
        &lv_font_montserrat_12,&lv_font_montserrat_14,&lv_font_montserrat_16,
        &lv_font_montserrat_18,&lv_font_montserrat_20,&lv_font_montserrat_24,
        &lv_font_montserrat_26};
    static const lv_font_t *const chinese[]={
        &mini_ui_cjk_12,&mini_ui_cjk_14,&mini_ui_cjk_16,&mini_ui_cjk_18,
        &mini_ui_cjk_20,&mini_ui_cjk_24,&mini_ui_cjk_26};
    static lv_font_t fonts[7];
    static bool ready;
    /* All calls are on the LVGL thread or during display setup before it starts. */
    if(!ready){
        for(unsigned i=0;i<7;i++){
            fonts[i]=*latin_fonts[i];fonts[i].fallback=chinese[i];
            if(fonts[i].line_height<chinese[i]->line_height)
                fonts[i].line_height=chinese[i]->line_height;
        }
        ready=true;
    }
    for(unsigned i=0;i<7;i++)if(latin==latin_fonts[i])return &fonts[i];
    return latin;
}
