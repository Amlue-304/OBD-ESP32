#!/usr/bin/env python3
"""Repeatable host checks. Generated output lives only in build/host."""
import argparse
import json
import os
from pathlib import Path
import shutil
import subprocess
import re
from statistics import median
import sys
sys.dont_write_bytecode = True
from prepare_bluetooth_fragmenter import corrected_source

ROOT = Path(__file__).resolve().parents[1]
FW = ROOT / 'firmware/mini-gauge'
OUT = ROOT / 'build/host'

def run(cmd, **kwargs):
    subprocess.run([str(x) for x in cmd], cwd=ROOT, check=True, **kwargs)

def cmake_path():
    installed = shutil.which('cmake')
    if installed:
        return installed
    for candidate in sorted((ROOT/'build/espressif-tools/python_env').glob('*/lib/python*/site-packages/cmake/data/bin/cmake')):
        if candidate.is_file():
            return candidate
    raise SystemExit('CMake is required: activate the ESP-IDF environment or install CMake.')

def compare_tile_renderers(exe, wire):
    trials = {path: [] for path in ('mosaic', 'tiles')}
    for _ in range(5):
        for path, samples in trials.items():
            output = subprocess.check_output([exe, *wire, path], cwd=ROOT, text=True)
            line = next(line for line in output.splitlines() if line.startswith('TILE_AB '))
            samples.append(json.loads(line.removeprefix('TILE_AB ')))
    hashes = {trial['pixel_hash'] for samples in trials.values() for trial in samples}
    if len(hashes) != 1:
        raise SystemExit(f'Tile A/B output differed: {trials}')
    metrics = ('preview_us', 'first_detail_us', 'complete_us', 'last_packet_to_full_us', 'warm_p95_us')
    medians = {
        path: {**{metric: median(s[metric] for s in samples) for metric in metrics},
               'cached_fps': round(median(s['frames'] * 1e6 / s['warm_us'] for s in samples), 1)}
        for path, samples in trials.items()
    }
    report = {'host': os.uname().machine, 'pixel_hash': hashes.pop(), 'medians': medians, 'trials': trials}
    (OUT/'tile-ab.json').write_text(json.dumps(report, indent=2) + '\n')
    print('Tile A/B host medians:', json.dumps(medians))

def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('--swift', action='store_true', help='also run the Swift phone-app checks')
    parser.add_argument('--sanitize', action='store_true')
    parser.add_argument('--artifacts', action='store_true', help='save optional UI images under build/host/artifacts')
    args = parser.parse_args()
    run([sys.executable, ROOT/'tools/test_firmware_baseline.py'])
    run([sys.executable, FW/'tools/generate_ui_fonts.py', '--check'])
    OUT.mkdir(parents=True, exist_ok=True)
    source = FW / 'managed_components/lvgl__lvgl'
    if not (source / 'CMakeLists.txt').is_file():
        parser.error('LVGL is missing: run idf.py -C firmware/mini-gauge reconfigure first.')
    config = FW / 'tests/host'
    log = OUT / 'lvgl-build.log'
    cmake = cmake_path()
    with log.open('w') as stream:
        run([cmake, '-S', source, '-B', OUT/'lvgl', '-DCMAKE_BUILD_TYPE=Release',
             f'-DLV_BUILD_CONF_PATH={config / "lv_conf.h"}', '-DCONFIG_LV_BUILD_EXAMPLES=OFF',
             '-DCONFIG_LV_BUILD_DEMOS=OFF', '-DCONFIG_LV_USE_THORVG_INTERNAL=OFF'], stdout=stream, stderr=subprocess.STDOUT)
        run([cmake, '--build', OUT/'lvgl', '--target', 'lvgl', '-j', str(min(os.cpu_count() or 2, 8))], stdout=stream, stderr=subprocess.STDOUT)
    fonts = [FW/'main/ui_fonts.c'] + [FW/f'main/fonts/mini_ui_cjk_{n}.c' for n in (12,14,16,18,20,24,26)]
    checks = {
      'ui-fonts': ([], ['tests/ui_fonts_test.c']),
      'boot-animation': ([], ['tests/boot_animation_test.c','main/boot_animation.c']),
      'dashboard': (['-I'+str(FW/'tests/device_host')], ['tests/dashboard_ui_test.c','main/dashboard_ui.c','main/pixel_home.c','main/pixel_mini_car.c','main/pixel_backgrounds.c','main/device_state.c','main/screen_care.c','main/accel_ui.c','main/accel_records.c']),
      'settings': ([], ['tests/device_settings_test.c','main/keypad.c','main/screen_care.c']),
      'maze-ui': ([], ['tests/maze_ui_test.c','main/maze_ui.c','main/maze_logic.c']),
      'device-services': (['-I'+str(FW/'tests/device_host')], ['tests/device_services_test.c','main/device_state.c','main/screen_care.c']),
    }
    env = os.environ.copy()
    if args.artifacts:
        (OUT/'artifacts').mkdir(exist_ok=True)
        env['OBD_TEST_ARTIFACTS'] = str(OUT/'artifacts')
    base = ['cc','-std=c11','-Wall','-Wextra','-Werror','-DLV_CONF_INCLUDE_SIMPLE','-I'+str(FW/'main'),'-I'+str(config),'-I'+str(source)]
    if args.sanitize: base += ['-fsanitize=address,undefined']
    sdk_fragmenter = Path(os.environ.get('IDF_PATH', str(ROOT/'build/esp-idf')))/'components/bt/host/bluedroid/hci/packet_fragmenter.c'
    if not sdk_fragmenter.is_file():
        parser.error('ESP-IDF source is required for the ACL regression; activate IDF_PATH first.')
    if sdk_fragmenter.is_file():
        original = sdk_fragmenter.read_text()
        fixed = corrected_source(original)
        for label, contents, flags in [('old', original, ['-DEXPECT_OLD_GUARD']), ('fixed', fixed, [])]:
            if label == 'old' and original == fixed:
                continue
            generated = re.sub(r'^#include .*$', '', contents, flags=re.MULTILINE)
            (OUT/'packet_fragmenter_under_test.c').write_text(generated)
            exe=OUT/f'acl-{label}'
            run(base+['-I'+str(OUT)]+flags+[FW/'tests/acl_fragment_test.c','-o',exe]);run([exe])
    for name,(flags,files) in checks.items():
        exe=OUT/name
        run(base[:1]+flags+base[1:]+[FW/f for f in files]+fonts+[OUT/'lvgl/lib/liblvgl.a','-lm','-lz','-o',exe])
        run([exe],env=env)
    # Screen care includes its own source and runs with the ESP-IDF stubs (NVS, timer, random).
    run(base[:1]+['-DESP_PLATFORM','-I'+str(FW/'tests/screen_care_host')]+base[1:]+
        [FW/'tests/screen_care_test.c',OUT/'lvgl/lib/liblvgl.a','-lm','-o',OUT/'screen-care'])
    run([OUT/'screen-care'])
    obd_sources=[FW/f'main/{name}.c' for name in ('obd_session','obd','telemetry')]
    run(base+[FW/'tests/obd_adapter_test.c',FW/'main/obd_adapter.c','-o',OUT/'obd-adapter'])
    run([OUT/'obd-adapter'])
    run(base+[FW/'tests/obd_test.c',FW/'main/obd.c','-o',OUT/'obd-response'])
    run([OUT/'obd-response'])
    run(base+[FW/'tests/obd_session_test.c',*obd_sources,'-o',OUT/'obd-session'])
    run([OUT/'obd-session'])
    run(base+[FW/'tests/obd_vehicle_replay_test.c',
              *obd_sources,'-o',OUT/'obd-vehicle-replay'])
    run([OUT/'obd-vehicle-replay'])
    run(base+[FW/'tests/clock_sync_test.c',
              '-o',OUT/'clock-sync'])
    run([OUT/'clock-sync'])
    run(base+['-pthread','-I'+str(FW/'tests/host'),FW/'tests/obd_transport_test.c',
              FW/'tests/host/freertos_mock.c',FW/'main/obd_transport.c',FW/'main/fuel_tracker.c',FW/'main/fuel_calibration.c',*obd_sources,
              '-o',OUT/'obd-transport'])
    run([OUT/'obd-transport'])
    run(base[:1]+['-I'+str(FW/'tests/wifi_host')]+base[1:]+
        [FW/'tests/wifi_manager_test.c', '-o', OUT/'wifi-manager'])
    run([OUT/'wifi-manager'])
    for name, files in {
      'device-state': ['tests/device_state_test.c','main/device_state.c'],
      'fuel-calibration': ['tests/fuel_calibration_test.c','main/fuel_calibration.c'],
      'fuel-tracker': ['tests/fuel_tracker_test.c','main/fuel_tracker.c'],
      'accel-timer': ['tests/accel_timer_test.c','main/accel_timer.c','main/accel_records.c'],
      'maze-logic': ['tests/maze_logic_test.c','main/maze_logic.c'],
    }.items():
        exe=OUT/name
        run(base+[FW/f for f in files]+['-lm','-o',exe]);run([exe])
    if args.swift:
        obd = [ROOT/f'ios/OBDMonitor/{name}.swift' for name in ('OBDProtocol', 'DiagnosticRouter', 'Telemetry', 'FaultCodes')]
        run(['swiftc','-O','-module-cache-path',OUT/'swift-cache',*obd,
             ROOT/'ios/Tests/FaultCodes/main.swift','-o',OUT/'swift-fault-codes'])
        run([OUT/'swift-fault-codes'])
        run(['swiftc','-O','-module-cache-path',OUT/'swift-cache',
             ROOT/'ios/OBDMonitor/FuelCalibration.swift',ROOT/'ios/Tests/Fuel/main.swift',
             '-o',OUT/'swift-fuel'])
        fuel_env = env.copy();fuel_env['FUEL_TEST_PACKET_PATH'] = str(OUT/'fuel-calibration-packet.bin')
        run([OUT/'swift-fuel'],env=fuel_env)
        run([OUT/'fuel-calibration',OUT/'fuel-calibration-packet.bin'])
        run(['swiftc','-O','-module-cache-path',OUT/'swift-cache',
             ROOT/'ios/OBDMonitor/RoundLinkPolicy.swift',ROOT/'ios/Tests/RoundLink/main.swift',
             '-o',OUT/'swift-round-link'])
        run([OUT/'swift-round-link'])
    print('Host checks passed; output: build/host')

if __name__ == '__main__': main()
