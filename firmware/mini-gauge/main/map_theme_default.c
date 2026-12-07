/* Shared phone/round palettes. Stable IDs retain existing offline caches. */
#include "map_theme.h"
#include "map_raster.h"

#define RGB565(r,g,b) (((r) >> 3) << 11 | ((g) >> 2) << 5 | ((b) >> 3))

static const map_palette palettes[MAP_THEME_COUNT] = {
    {"海岸霓虹",0xe6d9,0xa4b4,0x3187,0x3187,0xf258,0xffff,0x4e3b,0x760d,0xc5f6,0xa4b4,
        0xdabf,0x514e,0x6b6d,0x5592,0xbdd7,0x8b32,0xffde},
    {"绿色雷达",0x36c7,0x25a5,0x0941,0x1383,0xfdc4,0x0941,0x27d0,0x4708,0x2de6,0x1c64,
        0xff00,0x0200,0x06a3,0x16a7,0x7dee,0x1cc6,0x9fd2},
    {
        .name="夜色都市",.background=RGB565(37,41,48),.casing=RGB565(20,24,29),
        .road=RGB565(209,213,216),.minor=RGB565(156,166,174),
        .marker=RGB565(255,255,247),.outline=RGB565(15,19,23),
        .water=RGB565(49,72,84),.green=RGB565(61,83,69),
        .building=RGB565(65,71,75),.building_outline=RGB565(89,97,103),
        .route=RGB565(147,98,237),.route_outline=RGB565(51,32,64),
        .rail=RGB565(119,130,139),.light_rail=RGB565(125,160,163),
        .rail_bridge=RGB565(178,187,187),.tunnel=RGB565(111,112,133),.bridge=RGB565(224,219,190)
    },
    {
        .name="赛博霓虹",.background=RGB565(3,8,14),.casing=RGB565(4,23,32),
        .road=RGB565(29,208,227),.minor=RGB565(22,105,128),
        .marker=RGB565(240,255,255),.outline=RGB565(3,12,20),
        .water=RGB565(9,35,62),.green=RGB565(11,47,33),
        .building=RGB565(11,28,37),.building_outline=RGB565(19,65,74),
        .route=RGB565(255,36,179),.route_outline=RGB565(55,8,44),
        .rail=RGB565(113,106,182),.light_rail=RGB565(73,177,159),
        .rail_bridge=RGB565(163,202,222),.tunnel=RGB565(99,67,140),.bridge=RGB565(191,226,215)
    },
    {
        .name="复古纸地图",.background=RGB565(234,223,189),.casing=RGB565(200,172,129),
        .road=RGB565(229,185,118),.minor=RGB565(215,198,163),
        .marker=RGB565(255,254,241),.outline=RGB565(62,48,37),
        .water=RGB565(154,197,203),.green=RGB565(169,189,135),
        .building=RGB565(219,207,174),.building_outline=RGB565(198,185,156),
        .route=RGB565(159,34,38),.route_outline=RGB565(240,229,207),
        .rail=RGB565(129,113,96),.light_rail=RGB565(109,139,126),
        .rail_bridge=RGB565(188,167,128),.tunnel=RGB565(148,131,110),.bridge=RGB565(246,237,209)
    }
};

const map_palette *map_theme_palette(unsigned theme)
{
    return &palettes[theme % MAP_THEME_COUNT];
}

void map_theme_grid(uint16_t *pixels,int width,int height,unsigned theme)
{
    if(theme!=1||!pixels||width<=0||height<=0)return;
    const map_palette *p=map_theme_palette(theme);
    for(int x=width/2%40;x<width;x+=40)map_raster_line(pixels,width,height,x,0,x,height-1,1,x==width/2?p->minor:p->casing);
    for(int y=height/2%40;y<height;y+=40)map_raster_line(pixels,width,height,0,y,width-1,y,1,y==height/2?p->minor:p->casing);
}

void map_theme_preview(const uint16_t *source, uint16_t *target, unsigned width, unsigned height,
                       unsigned from, unsigned to, size_t first, size_t count)
{
    const map_palette *a = map_theme_palette(from);
    const map_palette *b = map_theme_palette(to);
    const uint16_t previous[] = {a->background, a->casing, a->road, a->minor,
        a->water, a->green, a->building, a->building_outline, a->rail, a->light_rail, a->rail_bridge, a->tunnel, a->bridge};
    const uint16_t next[] = {b->background, b->casing, b->road, b->minor,
        b->water, b->green, b->building, b->building_outline, b->rail, b->light_rail, b->rail_bridge, b->tunnel, b->bridge};
    size_t size = (size_t)width * height;
    for (size_t i = first; i < size && i - first < count; i++) {
        uint16_t colour = source[i];
        for (size_t k = 0; k < sizeof previous / sizeof *previous; k++) {
            if (colour == previous[k]) {
                colour = next[k];
                break;
            }
        }
        target[i] = colour;
    }
}
