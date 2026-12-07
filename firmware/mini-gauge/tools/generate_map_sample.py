#!/usr/bin/env python3
"""Generate a small LVGL road sample from explicitly downloaded OpenMapTiles PBFs.

Requires mapbox-vector-tile and shapely. Files are named TILEX_TILEY.pbf.
Only public example coordinates belong in generated firmware, never user locations.
"""
import argparse, math
from pathlib import Path
import mapbox_vector_tile
from shapely.geometry import LineString, box

WIDTH = 466
CENTER_LAT, CENTER_LON = 35.681236, 139.767125  # Tokyo Station
ZOOM = 14
SPAN = 0.5  # tiles across the screen
CLASSES = {'motorway': 3, 'trunk': 3, 'primary': 2, 'secondary': 2,
           'tertiary': 2, 'minor': 1, 'service': 1}

def main():
    p = argparse.ArgumentParser(description=__doc__)
    p.add_argument('tiles', type=Path)
    p.add_argument('output', type=Path)
    args = p.parse_args()
    n = 2 ** ZOOM
    cx = (CENTER_LON + 180) / 360 * n
    cy = (1 - math.asinh(math.tan(math.radians(CENTER_LAT))) / math.pi) / 2 * n
    clip = box(0, 0, WIDTH - 1, WIDTH - 1)
    roads = []
    for path in sorted(args.tiles.glob('*.pbf')):
        try:
            tx, ty = map(int, path.stem.split('_'))
        except ValueError:
            continue
        if not path.stat().st_size:
            continue
        layers = mapbox_vector_tile.decode(path.read_bytes(), default_options={'y_coord_down': True})
        layer = layers.get('transportation', {})
        extent = layer.get('extent', 4096)
        for feature in layer.get('features', []):
            level = CLASSES.get(feature.get('properties', {}).get('class'))
            geometry = feature.get('geometry', {})
            kind = geometry.get('type')
            if not level or kind not in ('LineString', 'MultiLineString'):
                continue
            segments = [geometry['coordinates']] if kind == 'LineString' else geometry['coordinates']
            for segment in segments:
                if len(segment) < 2:
                    continue
                coords = [((tx + x / extent - cx) / SPAN * WIDTH + WIDTH / 2,
                           (ty + y / extent - cy) / SPAN * WIDTH + WIDTH / 2) for x, y in segment]
                clipped = LineString(coords).intersection(clip).simplify(0.7, preserve_topology=False)
                lines = [clipped] if clipped.geom_type == 'LineString' else getattr(clipped, 'geoms', [])
                for line in lines:
                    if line.geom_type != 'LineString' or line.length < 2:
                        continue
                    points = []
                    for x, y in line.coords:
                        point = (round(x), round(y))
                        if not points or points[-1] != point:
                            points.append(point)
                    if len(points) >= 2:
                        roads.append((level, points))
    if not roads:
        raise SystemExit('No roads found; check tile filenames, zoom and coordinates.')
    if len(roads) > 500:
        raise SystemExit(f'{len(roads)} roads exceeds 500-object limit; reduce density.')
    roads.sort(key=lambda x:x[0])
    out = ['/* Generated from OpenStreetMap data via OpenFreeMap/OpenMapTiles. */', '#pragma once', '#include "lvgl.h"',
           'typedef struct { const lv_point_precise_t *points; unsigned count; unsigned level; } map_road;']
    for i, (_, points) in enumerate(roads):
        values = ','.join('{%d,%d}' % pt for pt in points)
        out.append(f'static const lv_point_precise_t sample_road_{i}[] = {{{values}}};')
    out.append('static const map_road tokyo_roads[] = {')
    for i, (level, _) in enumerate(roads):
        out.append(f'    {{sample_road_{i}, sizeof(sample_road_{i})/sizeof(sample_road_{i}[0]), {level}}},')
    out.append('};')
    args.output.write_text('\n'.join(out) + '\n')
    print(f'Wrote {len(roads)} road segments to {args.output}')

if __name__ == '__main__': main()
