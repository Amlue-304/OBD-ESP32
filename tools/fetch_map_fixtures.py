#!/usr/bin/env python3
"""Download four public Tokyo test tiles. Never requests the device's location."""
import gzip
import hashlib
import json
from pathlib import Path
import urllib.request

ROOT = Path(__file__).resolve().parents[1]/'build/support/map-fixtures'
LIMIT = 4*1024*1024

def fetch(url):
    request = urllib.request.Request(url, headers={'User-Agent': 'OBD-Monitor-test-fixtures/1.0'})
    with urllib.request.urlopen(request, timeout=30) as response:
        data = response.read(LIMIT+1)
    if len(data)>LIMIT:
        raise ValueError('Fixture exceeds size limit')
    if data[:2] == b'\x1f\x8b':
        data = gzip.decompress(data)
    if not data or len(data)>LIMIT:
        raise ValueError('Invalid fixture length')
    return data

def main():
    ROOT.mkdir(parents=True, exist_ok=True)
    tiles = [(x,y) for x in (14552,14553) for y in (6451,6452)]
    missing = [(x,y) for x,y in tiles if not (ROOT/f'{x}-{y}.pbf').is_file()]
    if not missing:
        print('Four public test fixtures already present; no network request.')
        return
    metadata = json.loads(fetch('https://tiles.openfreemap.org/planet'))
    template = metadata['tiles'][0]
    if not template.startswith('https://tiles.openfreemap.org/planet/') or not template.endswith('{z}/{x}/{y}.pbf'):
        raise ValueError('Unexpected map source')
    for x,y in missing:
        data = fetch(template.replace('{z}', '14').replace('{x}', str(x)).replace('{y}', str(y)))
        temp = ROOT/f'{x}-{y}.tmp'
        temp.write_bytes(data)
        temp.replace(ROOT/f'{x}-{y}.pbf')
    info = {'template': template, 'sha256': {f'{x}-{y}.pbf': hashlib.sha256((ROOT/f'{x}-{y}.pbf').read_bytes()).hexdigest() for x,y in tiles}}
    (ROOT/'manifest.json').write_text(json.dumps(info, indent=2)+'\n')
    print('Public fixtures saved under build/support/map-fixtures.')

if __name__ == '__main__':
    main()
