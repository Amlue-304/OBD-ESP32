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
    parser.add_argument('--swift', action='store_true', help='also replay public-map fixtures through the phone sender')
    parser.add_argument('--sanitize', action='store_true')
    parser.add_argument('--thread-sanitize', action='store_true', help='also check phone-map worker/front leases with ThreadSanitizer')
    parser.add_argument('--artifacts', action='store_true', help='save optional UI images under build/host/artifacts')
    parser.add_argument('--tile-ab', action='store_true', help='compare direct tiles with mosaics using the Swift wire fixtures')
    args = parser.parse_args()
    run([sys.executable, ROOT/'tools/test_firmware_baseline.py'])
    run([sys.executable, FW/'tools/generate_ui_fonts.py', '--check'])
    if args.tile_ab and not args.swift:
        parser.error('--tile-ab requires --swift')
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
    common = ['map_motion','map_heading','map_radar','map_fix','map_raster','map_theme_default','map_scale','map_vector','map_phone','map_block_cache','map_bank','map_match','map_render','map_navigation','map_demo','map_camera','map_view','map_ring','map_frame','map_engine','screen_care']
    checks = {
      'ui-fonts': ([], ['tests/ui_fonts_test.c']),
      'boot-animation': ([], ['tests/boot_animation_test.c','main/boot_animation.c']),
      'dashboard': (['-I'+str(FW/'tests/device_host')], ['tests/dashboard_ui_test.c','main/dashboard_ui.c','main/pixel_home.c','main/pixel_mini_car.c','main/device_state.c','main/map_fix.c','main/screen_care.c']),
      'settings': ([], ['tests/device_settings_test.c','main/keypad.c','main/screen_care.c']),
      'device-services': (['-I'+str(FW/'tests/device_host')], ['tests/device_services_test.c','main/device_state.c','main/map_fix.c','main/screen_care.c']),
      'map-ui': ([], ['tests/map_ui_test.c']+[f'main/{n}.c' for n in common]),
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
    obd_sources=[FW/f'main/{name}.c' for name in ('obd_session','obd','telemetry')]
    run(base+[FW/'tests/obd_test.c',FW/'main/obd.c','-o',OUT/'obd-response'])
    run([OUT/'obd-response'])
    run(base+[FW/'tests/obd_session_test.c',*obd_sources,'-o',OUT/'obd-session'])
    run([OUT/'obd-session'])
    run(base+[FW/'tests/clock_sync_test.c',
              '-o',OUT/'clock-sync'])
    run([OUT/'clock-sync'])
    run(base+['-pthread','-I'+str(FW/'tests/host'),FW/'tests/obd_transport_test.c',
              FW/'tests/host/freertos_mock.c',FW/'main/obd_transport.c',*obd_sources,
              '-o',OUT/'obd-transport'])
    run([OUT/'obd-transport'])
    run(base[:1]+['-I'+str(FW/'tests/wifi_host')]+base[1:]+
        [FW/'tests/wifi_manager_test.c', '-o', OUT/'wifi-manager'])
    run([OUT/'wifi-manager'])
    for name, files in {
      'nav-voice': ['tests/nav_voice_test.c','main/nav_voice.c','main/map_demo.c','main/map_scale.c'],
      'camera': ['tests/map_camera_test.c','main/map_camera.c'],
      'map-view': ['tests/map_view_test.c','main/map_view.c','main/map_fix.c'],
      'ring-frame': ['tests/map_ring_frame_test.c','main/map_ring.c','main/map_frame.c','main/map_scale.c','main/map_vector.c'],
      'engine': ['tests/map_engine_test.c','main/map_engine.c','main/map_view.c','main/map_ring.c','main/map_frame.c','main/map_fix.c','main/map_scale.c','main/map_vector.c'],
      'device-state': ['tests/device_state_test.c','main/device_state.c'],
      'fuel-calibration': ['tests/fuel_calibration_test.c','main/fuel_calibration.c'],
      'block': ['tests/map_block_test.c','main/map_block_cache.c','main/map_bank.c','main/map_phone.c','main/map_scale.c','main/map_vector.c'],
      'radar': ['tests/map_radar_test.c','main/map_radar.c','main/map_scale.c','main/map_vector.c'],
      'heading': ['tests/map_heading_test.c','main/map_heading.c','main/map_fix.c'],
      'road-match': ['tests/map_match_test.c','main/map_match.c','main/map_fix.c','main/map_motion.c','main/map_vector.c'],
      'phone': ['tests/map_phone_test.c','main/map_phone.c','main/map_block_cache.c','main/map_bank.c','main/map_scale.c','main/map_vector.c'],
      'phone-worker': ['tests/map_phone_worker_test.c','main/map_phone.c','main/map_block_cache.c','main/map_bank.c','main/map_scale.c','main/map_vector.c'],
    }.items():
        exe=OUT/name
        flags=['-DMAP_PHONE_WORKER_TEST','-pthread'] if name=='phone-worker' else []
        if name in ('block', 'phone', 'phone-worker'): files += ['main/map_theme_default.c','main/map_raster.c']
        run(base+flags+['-Wno-misleading-indentation']+[FW/f for f in files]+['-lm','-lz','-o',exe]);run([exe])
    if args.thread_sanitize:
        exe=OUT/'phone-worker-tsan'
        files=['tests/map_phone_worker_test.c','main/map_phone.c','main/map_block_cache.c','main/map_bank.c',
               'main/map_scale.c','main/map_vector.c','main/map_theme_default.c','main/map_raster.c']
        run(['cc','-std=c11','-O1','-g','-Wall','-Wextra','-Werror','-Wno-misleading-indentation',
             '-fsanitize=thread','-DMAP_PHONE_WORKER_TEST','-pthread','-I'+str(FW/'main')]+
            [FW/f for f in files]+['-lm','-lz','-o',exe])
        run([exe])
    if args.swift:
        run(['swiftc','-O','-module-cache-path',OUT/'swift-cache',
             ROOT/'ios/OBDMonitor/FuelCalibration.swift',ROOT/'ios/Tests/Fuel/main.swift',
             '-o',OUT/'swift-fuel'])
        fuel_env = env.copy();fuel_env['FUEL_TEST_PACKET_PATH'] = str(OUT/'fuel-calibration-packet.bin')
        run([OUT/'swift-fuel'],env=fuel_env)
        run([OUT/'fuel-calibration',OUT/'fuel-calibration-packet.bin'])
        run(['swiftc','-O','-module-cache-path',OUT/'swift-cache',
             ROOT/'ios/OBDMonitor/MapLinkPolicy.swift',ROOT/'ios/Tests/MapLink/main.swift',
             '-o',OUT/'swift-map-link'])
        run([OUT/'swift-map-link'])
        nav_env = env.copy()
        nav_dir = OUT/'navigation'
        nav_dir.mkdir(exist_ok=True)
        nav_env['NAV_TEST_OUTPUT'] = str(nav_dir)
        run(['swiftc','-O','-module-cache-path',OUT/'swift-cache',
             ROOT/'ios/OBDMonitor/NavigationCore.swift',ROOT/'ios/OBDMonitor/MapLinkPolicy.swift',
             ROOT/'ios/Tests/Navigation/main.swift','-o',OUT/'swift-navigation'])
        run([OUT/'swift-navigation'],env=nav_env)
        run(base+[FW/'tests/map_navigation_test.c',FW/'main/map_navigation.c','-lm','-o',OUT/'navigation-wire'])
        run([OUT/'navigation-wire'],env=nav_env)
        objects=[]
        for path in [ROOT/'ios/OBDMonitor/PhoneMapRenderer.c']+[FW/f'main/{n}.c' for n in ('map_vector','map_raster','map_render','map_scale','map_theme_default','map_match','map_fix')]:
            obj=OUT/(path.stem+'.o');run(['cc','-O2','-I'+str(FW/'main'),'-c',path,'-o',obj]);objects.append(obj)
        files=[ROOT/f'ios/OBDMonitor/{name}.swift' for name in ('NavigationCore','MapLinkPolicy','PhoneMapPrototype','PhoneMapDatabase','PhoneMapTiles')]
        swift = ['swiftc','-O','-parse-as-library','-module-cache-path',OUT/'swift-cache','-import-objc-header',ROOT/'ios/OBDMonitor/PhoneMapRenderer.h']
        run(swift+files+[ROOT/'ios/Tests/PhoneMapPrototype/main.swift']+objects+['-lz','-lsqlite3','-o',OUT/'swift-prototype'])
        run([OUT/'swift-prototype',OUT])
        run(swift+files+[ROOT/'ios/Tests/PhoneMapTiles/main.swift']+objects+['-lz','-lsqlite3','-o',OUT/'swift-tiles'])
        run([OUT/'swift-tiles',OUT])
        wire = [OUT/'swift-tiles-wire.bin',OUT/'swift-preview-150-wire.bin']
        run([OUT/'map-ui',*wire],env=env)
        if args.tile_ab:
            run([OUT/'map-ui',*wire,'tiles'],env=env)
            exe = OUT/'map-ui-ab'
            flags = [flag for flag in base if not flag.startswith('-fsanitize=')]
            run(flags+['-O2']+[FW/f for f in checks['map-ui'][1]]+fonts+
                [OUT/'lvgl/lib/liblvgl.a','-lm','-lz','-o',exe])
            compare_tile_renderers(exe, wire)
    print('Host checks passed; output: build/host')

if __name__ == '__main__': main()
