#!/usr/bin/env python3
"""Regenerate the fixed, high-pitched Mandarin turn prompts on macOS."""
from array import array
from pathlib import Path
import subprocess
import sys
import tempfile
import wave

ROOT = Path(__file__).resolve().parents[1]
OUT = ROOT/'firmware/mini-gauge/main/audio'
PROMPTS = {
    'km_left': '一公里，左转',
    'km_right': '一公里，右转',
    'm500': '五百米',
    'm200': '两百米',
    'm100': '一百米',
    'm50': '五十米',
    'm10': '十米',
    'left': '左转',
    'right': '右转',
}
PLAYBACK_RATE = 22050
PITCH_FACTOR = 1.22


def cartoon_pcm(samples, lead_ms):
    # Faster playback raises pitch without runtime DSP or an audio heap buffer.
    # Trim silent tails and fade each clip to avoid clicks at the ES8311 output.
    active = [i for i, value in enumerate(samples) if abs(value) > 80]
    if not active:
        raise ValueError('Speech synthesis produced silence')
    start = max(0, active[0] - 1200)
    end = min(len(samples), active[-1] + 1103)
    samples = samples[start:end]
    # The codec can take a moment to unmute; keep the first numeral off that edge.
    result = array('h', [0]) * int(PLAYBACK_RATE * lead_ms / 1000)
    for i in range(int(len(samples) / PITCH_FACTOR)):
        position = i * PITCH_FACTOR
        index = int(position)
        fraction = position - index
        next_index = min(index + 1, len(samples) - 1)
        value = samples[index] * (1 - fraction) + samples[next_index] * fraction
        fade = min(1.0, i / 220, (int(len(samples) / PITCH_FACTOR) - 1 - i) / 220)
        result.append(int(max(-32768, min(32767, value * max(0.0, fade)))))
    return result


def main():
    OUT.mkdir(parents=True, exist_ok=True)
    with tempfile.TemporaryDirectory() as folder:
        temp = Path(folder)
        for name, words in PROMPTS.items():
            aiff, wav = temp/f'{name}.aiff', temp/f'{name}.wav'
            subprocess.run(['say', '-v', 'Tingting', '-r', '115', '-o', str(aiff), words], check=True)
            subprocess.run(['afconvert', '-f', 'WAVE', '-d', f'LEI16@{PLAYBACK_RATE}', '-c', '1', str(aiff), str(wav)], check=True)
            with wave.open(str(wav), 'rb') as source:
                assert (source.getnchannels(), source.getsampwidth(), source.getframerate()) == (1, 2, PLAYBACK_RATE)
                samples = array('h')
                samples.frombytes(source.readframes(source.getnframes()))
            if sys.byteorder != 'little':
                samples.byteswap()
            clip = cartoon_pcm(samples, 180 if name.startswith('m') else 75)
            if sys.byteorder != 'little':
                clip.byteswap()
            (OUT/f'{name}.pcm').write_bytes(clip.tobytes())
            print(f'{name}: {len(clip) / PLAYBACK_RATE:.2f}s, {len(clip) * 2} bytes')


if __name__ == '__main__':
    main()
