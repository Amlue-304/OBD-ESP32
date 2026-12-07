#!/usr/bin/env python3
"""Derive iPhone AppIcon PNGs from the unchanged user-supplied JPEG using macOS sips."""
import json
import pathlib
import subprocess

ROOT = pathlib.Path(__file__).resolve().parents[1]
SOURCE = ROOT / 'ios/IconSource/56AC04DF-7551-424E-A3A7-7EB5AB809745.jpeg'
CATALOG = ROOT / 'ios/OBDMonitor/Assets.xcassets'
OUTPUT = CATALOG / 'AppIcon.appiconset'


def main():
    OUTPUT.mkdir(parents=True, exist_ok=True)
    images = []
    for points in (20, 29, 40, 60):
        for scale in (2, 3):
            pixels = points * scale
            filename = 'AppIcon-{}.png'.format(pixels)
            subprocess.run(['sips', '-s', 'format', 'png', '-z', str(pixels),
                            str(pixels), str(SOURCE), '--out', str(OUTPUT / filename)],
                           check=True, stdout=subprocess.DEVNULL)
            images.append({'filename': filename, 'idiom': 'iphone',
                           'scale': '{}x'.format(scale), 'size': '{0}x{0}'.format(points)})
    subprocess.run(['sips', '-s', 'format', 'png', '-z', '1024', '1024', str(SOURCE),
                    '--out', str(OUTPUT / 'AppIcon-1024.png')],
                   check=True, stdout=subprocess.DEVNULL)
    images.append({'filename': 'AppIcon-1024.png', 'idiom': 'ios-marketing',
                   'scale': '1x', 'size': '1024x1024'})
    for path, content in ((CATALOG / 'Contents.json', {'info': {'author': 'xcode', 'version': 1}}),
                          (OUTPUT / 'Contents.json', {'images': images, 'info': {'author': 'xcode', 'version': 1}})):
        path.write_text(json.dumps(content, indent=2) + '\n')
    SOURCE.with_name('AppIcon.xcconfig').write_text('MINIMONITOR_APPICON = AppIcon\n')


if __name__ == '__main__':
    main()
