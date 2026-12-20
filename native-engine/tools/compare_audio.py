"""Compare NDSP and direct ADPCM producer times across two game logs."""
import argparse
from pathlib import Path
import re

WORK = re.compile(r'Audio work: avgUs=(\d+) peakUs=(\d+) PCMframes=(\d+) decodeFallbacks=(\d+)')
DIRECT = re.compile(r'Direct audio: SFX=(\d+) music=(\d+) submitted=(\d+) loops=(\d+) stops=(\d+) fallback=(\d+)')

def summarize(text):
    blocks = [tuple(map(int, row)) for row in WORK.findall(text)]
    if not blocks:
        raise ValueError('No complete 300-block audio window. Enable debug-log.flag and play longer.')
    direct = DIRECT.findall(text)
    return dict(blocks=len(blocks)*300, average=sum(b[0] for b in blocks)/len(blocks),
                peak=max(b[1] for b in blocks), counters=tuple(map(int,direct[-1])) if direct else None)

def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('ndsp', type=Path)
    parser.add_argument('adpcm', type=Path)
    args = parser.parse_args()
    base, test = [path.read_text(errors='replace') for path in (args.ndsp, args.adpcm)]
    try:
        a, b = summarize(base), summarize(test)
    except ValueError as exc:
        parser.error(str(exc))
    if a['counters'] or 'mode=23 DSP dry voices' not in base or 'firmware=original NDSP' not in base:
        parser.error('First log must contain the original NDSP PCM baseline.')
    if not b['counters'] or not b['counters'][2]:
        parser.error('Second log has no direct submissions. Check mixer setting and bank availability.')
    for label, row in [('NDSP',a),('ADPCM',b)]:
        print(f"{label:5}   {row['blocks']} blocks   mean {row['average']:.1f} us   peak {row['peak']} us")
    if a['average']:
        print(f"Mean producer wall time change  {100*(b['average']/a['average']-1):+.1f}%")
    print("SFX starts %d   music starts %d   submitted %d   loops %d   stops %d   fallbacks %d" % b['counters'])
    print("Use matched scenes. This measures producer wall time only.")

if __name__ == '__main__':
    main()
