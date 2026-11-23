"""Report the tone span and the longest silent gap inside it in a QEMU WAV capture."""
import sys
import wave
from array import array


def main(path, window_ms=5):
    with wave.open(path, 'rb') as w:
        rate, channels = w.getframerate(), w.getnchannels()
        data = array('h')
        data.frombytes(w.readframes(w.getnframes()))
    step = rate * window_ms // 1000 * channels
    loud = [max(abs(x) for x in data[i:i + step]) > 500 for i in range(0, len(data) - step + 1, step)]
    if True not in loud:
        print('no tone found')
        return 1
    first, last = loud.index(True), len(loud) - 1 - loud[::-1].index(True)
    gap = longest = 0
    for flag in loud[first:last + 1]:
        gap = 0 if flag else gap + 1
        longest = max(longest, gap)
    print('tone %.3f s, longest gap inside %d ms (%d ms windows)' % ((last - first + 1) * window_ms / 1000,
                                                                 longest * window_ms, window_ms))
    return 0


if __name__ == '__main__':
    sys.exit(main(sys.argv[1]))
