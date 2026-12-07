#include "device_state.h"
#include <assert.h>
#include <stdio.h>
int main(void)
{
    device_power p = device_power_decode(0x20, 0, 100);
    assert(p.valid && p.usb && !p.battery_present && p.percent == -1 && !p.charging);
    p = device_power_decode(0x28, 0x20, 78);
    assert(p.battery_present && p.usb && p.charging && p.percent == 78);
    p = device_power_decode(8, 0x40, 0);
    assert(!p.usb && !p.charging && p.percent == 0);
    assert(device_power_decode(8, 0, 255).percent == -1);
    assert(device_power_decode(8, 0, -1).percent == -1);
    assert(device_power_decode(0x28, 8, 50).usb == false);
    device_key k = {.armed = true};
    assert(!device_key_update(&k, true, 10));
    assert(!device_key_update(&k, false, 20));
    assert(!device_key_update(&k, true, 30));
    assert(!device_key_update(&k, true, 75));
    assert(!device_key_update(&k, true, 5000));
    assert(!device_key_update(&k, false, 5010));
    assert(device_key_update(&k, false, 5050));
    assert(!device_key_update(&k, false, 5100));
    k = (device_key){.raw = true, .stable = true};
    assert(!device_key_update(&k, false, 10));
    assert(!device_key_update(&k, false, 50));
    assert(!device_key_update(&k, true, 100));
    assert(!device_key_update(&k, true, 150));
    assert(!device_key_update(&k, false, 200));
    assert(device_key_update(&k, false, 240));
    car_usb_power car = {0};
    car_usb_config config = {true, CAR_USB_DEFAULT_DELAY};
    device_power battery = {.valid = true, .battery_present = true};
    device_power usb = {.valid = true, .battery_present = true, .usb = true};
    device_power unknown = {0};
    assert(!car_usb_power_update(&car, config, battery, false, 1000));
    assert(car.deadline_ms == 181000); /* Enabling while already unplugged starts the timer. */
    assert(!car_usb_power_update(&car, config, battery, false, 180999));
    assert(car_usb_power_update(&car, config, battery, false, 181000));
    assert(!car_usb_power_update(&car, config, battery, false, 195999));
    assert(car_usb_power_update(&car, config, battery, false, 196000));
    assert(!car_usb_power_update(&car, config, battery, false, 999000));
    assert(!car_usb_power_update(&car, config, usb, true, 1000000));
    assert(car.deadline_ms == 0 && car.attempts == 0);
    assert(!car_usb_power_update(&car, config, battery, false, 1001000));
    assert(!car_usb_power_update(&car, config, battery, true, 1181000));
    assert(!car_usb_power_update(&car, config, battery, true, 1300000));
    assert(car.deadline_ms == 0);
    assert(!car_usb_power_update(&car, config, battery, false, 1301000));
    assert(car.deadline_ms == 1481000); /* Full delay on leaving the driving screen. */
    assert(!car_usb_power_update(&car, config, unknown, false, 1481000));
    assert(!car_usb_power_update(&car, config, battery, false, 1482000));
    assert(!car_usb_power_update(&car, config, usb, false, 1483000));
    assert(car.deadline_ms == 0); /* USB insertion cancels the battery countdown. */
    assert(!car_usb_power_update(&car, config, usb, false, 1763000));
    assert(!car_usb_power_update(&car, config, battery, false, 1764000));
    assert(car.deadline_ms == 1944000); /* Unplugging starts a full delay. */
    assert(!car_usb_power_update(&car, (car_usb_config){false, 3}, battery, false, 1484000));
    assert(car.deadline_ms == 0);
    assert(car_usb_delay_valid(1) && car_usb_delay_valid(3) &&
           car_usb_delay_valid(5) && car_usb_delay_valid(10));
    assert(!car_usb_delay_valid(0) && !car_usb_delay_valid(4));
    assert(!car_usb_power_update(&car, (car_usb_config){true, 5}, battery, false, 1500000));
    assert(car.deadline_ms == 1800000);
    device_power usb_only = {.valid = true, .usb = true};
    assert(!car_usb_power_update(&car, config, usb_only, true, 1501000));
    assert(!car_usb_power_update(&car, config, usb_only, false, 1502000));
    assert(!car_usb_power_update(&car, config, usb_only, false, 1681999));
    assert(!car_usb_power_update(&car, config, usb_only, false, 1682000));
    assert(car.deadline_ms == 0);
    idle_return_state idle = {0};
    assert(idle_return_delay_valid(0) && idle_return_delay_valid(5) &&
           idle_return_delay_valid(10) && idle_return_delay_valid(30));
    assert(!idle_return_delay_valid(3));
    assert(!idle_return_update(&idle, 10, true, 1000));
    assert(idle.deadline_ms == 601000);
    assert(!idle_return_update(&idle, 10, true, 600999));
    assert(!idle_return_update(&idle, 10, false, 601000));
    assert(idle.deadline_ms == 0); /* RPM or navigation resumed. */
    assert(!idle_return_update(&idle, 5, true, 700000));
    assert(idle_return_update(&idle, 5, true, 1000000));
    assert(!idle_return_update(&idle, 5, true, 1014999));
    assert(idle_return_update(&idle, 5, true, 1015000));
    assert(!idle_return_update(&idle, 5, true, 2000000));
    assert(!idle_return_update(&idle, 0, true, 2001000) && idle.deadline_ms == 0);
    map_stationary_state parked = {0};
    map_location_sample fix = {.fresh=true,.latitude_e7=356812360,.longitude_e7=1397671250,
                               .speed_cm_s=0,.accuracy_cm=500};
    assert(!map_stationary_update(&parked,true,fix,1000));
    assert(parked.timer.deadline_ms==301000);
    fix.latitude_e7+=900; /* Ten metres of GPS drift does not count as a drive. */
    assert(!map_stationary_update(&parked,true,fix,300999));
    assert(map_stationary_update(&parked,true,fix,301000));
    assert(!map_stationary_update(&parked,false,fix,301001));
    assert(parked.timer.deadline_ms==0&&!parked.anchor_valid);

    fix.latitude_e7=356812360;
    assert(!map_stationary_update(&parked,true,fix,400000));
    fix.latitude_e7+=3000; /* About 33 m from the last anchor. */
    assert(!map_stationary_update(&parked,true,fix,600000));
    assert(parked.timer.deadline_ms==900000);
    assert(!map_stationary_update(&parked,true,(map_location_sample){0},700000));
    assert(!map_stationary_update(&parked,true,fix,899999));
    assert(map_stationary_update(&parked,true,fix,900000));
    assert(!map_stationary_update(&parked,false,fix,900001));

    fix.latitude_e7=356812360;fix.speed_cm_s=120;
    assert(!map_stationary_update(&parked,true,fix,1000000));
    assert(!map_stationary_update(&parked,true,fix,1299999));
    assert(parked.timer.deadline_ms==1599999); /* Fresh travel speed renews the timer. */
    fix.fresh=false;
    assert(map_stationary_update(&parked,true,fix,1599999));
    assert(!map_stationary_update(&parked,false,fix,1600000));
    puts("Power telemetry and button debounce checks passed");
}
