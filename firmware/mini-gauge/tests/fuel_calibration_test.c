#include "fuel_calibration.h"
#include <assert.h>
#include <stdio.h>
#include <stdlib.h>

int main(int argc, char **argv)
{
    fuel_calibration_init();
    assert(!fuel_calibration_active());
    assert(fuel_calibration_display(180 * 100.0 / 255) > 70.58);
    const uint8_t mini[] = {82, 9, 1, 1, 1, 180, 100};
    assert(fuel_calibration_receive(mini, sizeof mini));
    fuel_calibration_set_session(true);
    assert(!fuel_calibration_active());
    assert(fuel_calibration_receive(mini, sizeof mini));
    assert(fuel_calibration_active());
    assert(fuel_calibration_display(180 * 100.0 / 255) == 100);
    double before = fuel_calibration_display(50 * 100.0 / 255);
    assert(before > 27.77 && before < 27.78);
    const uint8_t paired[] = {82, 9, 1, 1, 2, 50, 40, 180, 100};
    assert(fuel_calibration_receive(paired, sizeof paired));
    assert(fuel_calibration_display(50 * 100.0 / 255) == 40);
    assert(fuel_calibration_display(115 * 100.0 / 255) == 70);
    assert(fuel_calibration_display(255 * 100.0 / 255) == 100);
    uint8_t invalid[] = {82, 9, 1, 1, 2, 180, 100, 50, 40};
    assert(!fuel_calibration_receive(invalid, sizeof invalid));
    assert(fuel_calibration_display(180 * 100.0 / 255) == 100);
    fuel_calibration_set_session(false);
    fuel_calibration_set_session(true);
    assert(!fuel_calibration_active());
    assert(fuel_calibration_display(180 * 100.0 / 255) < 71);
    const uint8_t disable[] = {82, 9, 1, 0, 0};
    assert(fuel_calibration_receive(disable, sizeof disable));
    assert(!fuel_calibration_active());
    assert(fuel_calibration_display(180 * 100.0 / 255) < 71);
    uint8_t sample[7];
    fuel_calibration_sample_packet(sample, 1000);
    assert(sample[3] == 0);
    fuel_calibration_note_sample(180 * 100.0 / 255, 1000);
    fuel_calibration_sample_packet(sample, 4000);
    assert(sample[3] == 1 && sample[4] == 180 && sample[5] == 3);
    fuel_calibration_sample_packet(sample, 302000);
    assert(sample[3] == 0);
    fuel_calibration_clear_sample();
    fuel_calibration_sample_packet(sample, 1000);
    assert(sample[3] == 0);
    if (argc > 1) {
        FILE *file = fopen(argv[1], "rb"); assert(file);
        uint8_t packet[20]; size_t length = fread(packet, 1, sizeof packet, file);
        assert(!ferror(file) && feof(file)); fclose(file);
        assert(fuel_calibration_receive(packet, length));
        assert(fuel_calibration_display(180 * 100.0 / 255) == 100);
        assert(fuel_calibration_display(50 * 100.0 / 255) == 40);
        assert(fuel_calibration_display(115 * 100.0 / 255) == 70);
    }
    puts("Fuel calibration tests passed");
}
