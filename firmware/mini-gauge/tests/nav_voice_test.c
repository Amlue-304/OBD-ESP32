#include "nav_voice.h"
#include "map_demo.h"
#include <assert.h>
#include <stdio.h>

static map_navigation_info guide(uint16_t maneuver, uint8_t turn, uint32_t meters)
{
    return (map_navigation_info){.active=true,.guidance_fresh=true,.flags=MAP_NAV_ACTIVE,
        .route_id=8,.revision=2,.maneuver_id=maneuver,.turn=turn,.next_m=meters};
}

static void expect(nav_voice_state *state, map_navigation_info *nav, uint32_t meters, nav_voice_cue cue)
{
    nav->next_m=meters;
    assert(nav_voice_update(state,*nav,true,true,false)==cue);
    assert(nav_voice_update(state,*nav,true,true,false)==NAV_VOICE_NONE);
}

int main(void)
{
    nav_voice_state state={0};
    map_navigation_info nav=guide(11,1,1200);
    expect(&state,&nav,1200,NAV_VOICE_NONE);
    nav.next_m=1000;
    assert(nav_voice_update(&state,nav,false,true,false)==NAV_VOICE_NONE);
    nav.guidance_fresh=false;
    assert(nav_voice_update(&state,nav,true,true,false)==NAV_VOICE_NONE);
    nav.guidance_fresh=true;
    nav.flags|=MAP_NAV_PAUSED;
    assert(nav_voice_update(&state,nav,true,true,false)==NAV_VOICE_NONE);
    nav.flags=MAP_NAV_ACTIVE;
    expect(&state,&nav,1000,NAV_VOICE_KM_LEFT);
    expect(&state,&nav,500,NAV_VOICE_M500);
    expect(&state,&nav,200,NAV_VOICE_M200);
    expect(&state,&nav,100,NAV_VOICE_M100);
    expect(&state,&nav,50,NAV_VOICE_M50);
    expect(&state,&nav,10,NAV_VOICE_M10);
    expect(&state,&nav,5,NAV_VOICE_LEFT);
    expect(&state,&nav,7,NAV_VOICE_NONE); /* GPS jitter does not replay a cue. */
    expect(&state,&nav,0,NAV_VOICE_NONE);

    nav=guide(12,4,1500);
    expect(&state,&nav,1500,NAV_VOICE_NONE);
    expect(&state,&nav,999,NAV_VOICE_KM_RIGHT);
    expect(&state,&nav,499,NAV_VOICE_M500);
    expect(&state,&nav,199,NAV_VOICE_M200);
    expect(&state,&nav,99,NAV_VOICE_M100);
    expect(&state,&nav,49,NAV_VOICE_M50);
    expect(&state,&nav,9,NAV_VOICE_M10);
    expect(&state,&nav,4,NAV_VOICE_RIGHT);

    nav=guide(13,7,1200); /* Unsupported maneuvers stay visual only. */
    expect(&state,&nav,1200,NAV_VOICE_NONE);
    expect(&state,&nav,1,NAV_VOICE_NONE);
    nav=guide(14,11,300); /* Do not announce a missed 1 km or 500 m. */
    expect(&state,&nav,300,NAV_VOICE_NONE);
    expect(&state,&nav,90,NAV_VOICE_M100);
    expect(&state,&nav,4,NAV_VOICE_LEFT); /* Skip stale intermediate prompts. */
    nav=guide(15,12,1200);
    expect(&state,&nav,1200,NAV_VOICE_NONE);
    expect(&state,&nav,4,NAV_VOICE_RIGHT);
    nav=guide(16,2,1000);
    nav.flags|=MAP_NAV_OFF_ROUTE;
    assert(nav_voice_update(&state,nav,true,true,false)==NAV_VOICE_NONE);
    nav.flags=MAP_NAV_ACTIVE;
    expect(&state,&nav,1000,NAV_VOICE_KM_RIGHT);
    nav.active=false;
    assert(nav_voice_update(&state,nav,true,true,false)==NAV_VOICE_NONE);

    map_demo_start(0);
    int counts[NAV_VOICE_RIGHT+1]={0};
    uint32_t demo_revision=map_demo_navigation(0).revision;
    bool looped=false;
    int64_t last_50=-1,last_10=-1;
    for (int64_t ms=0; ms<120000; ms+=50) {
        map_demo_step(ms);
        if (map_demo_navigation(ms).revision!=demo_revision) { looped=true; break; }
        nav_voice_cue cue=nav_voice_update(&state,map_demo_navigation(ms),true,true,true);
        counts[cue]++;
        if(cue==NAV_VOICE_M50)last_50=ms;
        if(cue==NAV_VOICE_M10){assert(last_50>=0&&ms-last_50>=900);last_10=ms;}
        if(cue==NAV_VOICE_LEFT||cue==NAV_VOICE_RIGHT)
            assert(last_10>=0&&ms-last_10>=900);
    }
    assert(looped);
    printf("Replay: 1km L/R=%d/%d, 500=%d, 200=%d, 100=%d, 50=%d, 10=%d, turn L/R=%d/%d\n",
        counts[NAV_VOICE_KM_LEFT],counts[NAV_VOICE_KM_RIGHT],counts[NAV_VOICE_M500],
        counts[NAV_VOICE_M200],counts[NAV_VOICE_M100],counts[NAV_VOICE_M50],
        counts[NAV_VOICE_M10],counts[NAV_VOICE_LEFT],counts[NAV_VOICE_RIGHT]);
    /* The simulator's final leg starts inside 1 km, so that left has no 1 km cue. */
    assert(counts[NAV_VOICE_KM_LEFT]==1 && counts[NAV_VOICE_KM_RIGHT]==1);
    assert(counts[NAV_VOICE_M500]==3 && counts[NAV_VOICE_M200]==3 && counts[NAV_VOICE_M100]==3);
    assert(counts[NAV_VOICE_M50]==3 && counts[NAV_VOICE_M10]==3);
    assert(counts[NAV_VOICE_LEFT]==2 && counts[NAV_VOICE_RIGHT]==1);
    map_demo_stop();
    puts("Navigation distance speech triggers passed");
    return 0;
}
