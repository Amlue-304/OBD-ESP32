#include "map_scale.h"
#include "map_vector.h"
#include <math.h>
unsigned map_scale_width(unsigned zoom)
{
    static const unsigned widths[]={150,400,1000};
    return widths[zoom%3];
}
double map_scale_span(int32_t latitude_e7,unsigned width_m)
{
    if(latitude_e7<-850000000||latitude_e7>850000000||!width_m)return 0;
    const double radians=3.14159265358979323846/180.0;
    double meters_per_tile=cos(latitude_e7/1e7*radians)*40075016.686/MAP_VECTOR_WORLD;
    return width_m/meters_per_tile;
}
