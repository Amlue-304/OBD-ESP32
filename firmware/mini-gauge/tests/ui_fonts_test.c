#include "ui_fonts.h"
#include <assert.h>
#include <stdio.h>

int main(void)
{
    lv_init();
    const lv_font_t *fonts[]={&lv_font_montserrat_12,&lv_font_montserrat_14,
        &lv_font_montserrat_16,&lv_font_montserrat_18,&lv_font_montserrat_20,
        &lv_font_montserrat_24,&lv_font_montserrat_26};
    FILE *file=fopen("firmware/mini-gauge/main/fonts/ui_characters.txt","rb");
    assert(file);unsigned count=0;int byte;
    while((byte=fgetc(file))!=EOF){
        if(byte=='\n')continue;
        unsigned cp=(unsigned)byte,remaining=0;
        if(cp>=0xf0){cp&=7;remaining=3;}
        else if(cp>=0xe0){cp&=15;remaining=2;}
        else if(cp>=0xc0){cp&=31;remaining=1;}
        while(remaining--){byte=fgetc(file);assert(byte>=0x80&&byte<=0xbf);cp=(cp<<6)|(byte&63);}
        for(unsigned i=0;i<sizeof(fonts)/sizeof(fonts[0]);i++){
            lv_font_glyph_dsc_t glyph;
            assert(lv_font_get_glyph_dsc(ui_font(fonts[i]),&glyph,cp,0));
            assert(!glyph.is_placeholder);
        }
        count++;
    }
    fclose(file);assert(count>200);
    printf("Chinese UI font coverage: %u characters at seven sizes passed\n",count);
    return 0;
}
