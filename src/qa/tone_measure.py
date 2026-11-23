"""Split a QEMU WAV capture into tone segments and measure each channel.

  tone_measure.py OUT.WAV [--gap MS]

Segments are separated by at least --gap milliseconds (default 150) of
silence. For every segment the script prints its start, duration and the
frequency of each channel from rising threshold crossings. --window S also
prints the frequencies of consecutive S-second windows, and --period F counts
the cycles of the first channel whose length differs from an F Hz period by
more than three samples (gaps and discontinuities)."""
import argparse
import sys
import wave
from array import array


def frequency(samples, rate):
    if not samples:
        return 0.0
    peak = max(abs(x) for x in samples)
    if peak < 500:
        return 0.0
    threshold = peak / 4
    armed, rises = False, []
    for i, x in enumerate(samples):
        if x < -threshold:
            armed = True
        elif armed and x > threshold:
            rises.append(i)
            armed = False
    if len(rises) < 3:
        return 0.0
    return (len(rises) - 1) * rate / (rises[-1] - rises[0])


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument('wav')
    ap.add_argument('--gap', type=int, default=150)
    ap.add_argument('--window', type=float)
    ap.add_argument('--period', type=float)
    a = ap.parse_args()
    with wave.open(a.wav, 'rb') as w:
        rate, channels, width = w.getframerate(), w.getnchannels(), w.getsampwidth()
        raw = w.readframes(w.getnframes())
    if width != 2:
        print('16-bit captures only')
        return 1
    data = array('h')
    data.frombytes(raw[:len(raw) // 2 * 2])
    frames = len(data) // channels
    window = rate // 200                     # 5 ms
    loud = []
    for start in range(0, frames - window + 1, window):
        chunk = data[start * channels:(start + window) * channels]
        loud.append(max(abs(x) for x in chunk) > 500)
    segments, begin, quiet = [], None, 0
    limit = a.gap // 5
    for i, flag in enumerate(loud + [False] * (limit + 1)):
        if flag:
            if begin is None:
                begin = i
            quiet = 0
        elif begin is not None:
            quiet += 1
            if quiet > limit:
                segments.append((begin, i - quiet))
                begin, quiet = None, 0
    print('%s: %d Hz, %d channel(s), %.3f s, %d segment(s)' % (a.wav, rate, channels, frames / rate, len(segments)))
    for first, last in segments:
        f0, f1 = first * window, (last + 1) * window
        cols = []
        for c in range(channels):
            cols.append('%.1f Hz' % frequency(data[f0 * channels + c:f1 * channels:channels], rate))
        print('  %.3f s + %.3f s: %s' % (f0 / rate, (f1 - f0) / rate, ' / '.join(cols)))
    if a.window:
        step = int(a.window * rate)
        for f0 in range(0, frames, step):
            cols = ['%.1f' % frequency(data[f0 * channels + c:(f0 + step) * channels:channels], rate) for c in range(channels)]
            print('  window %.2f s: %s' % (f0 / rate, ' / '.join(cols)))
    if a.period:
        left = data[0::channels]
        peak = max(abs(x) for x in left) if left else 0
        armed, rises = False, []
        for i, x in enumerate(left):
            if x < -peak / 4:
                armed = True
            elif armed and x > peak / 4:
                rises.append(i)
                armed = False
        expected = rate / a.period
        odd = [(rises[k] / rate, rises[k + 1] - rises[k]) for k in range(len(rises) - 1)
               if abs(rises[k + 1] - rises[k] - expected) > 3]
        print('  %d cycles, %d irregular: %s' % (len(rises), len(odd), ' '.join('%.3f:%d' % o for o in odd[:24])))
    return 0


if __name__ == '__main__':
    sys.exit(main())
