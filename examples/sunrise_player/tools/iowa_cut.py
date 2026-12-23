#!/usr/bin/env python3
"""Cut the University of Iowa MIS takes the sunrise instruments use.

usage: iowa_cut.py TAKES SOURCE_DIR OUT_DIR

TAKES lists one note per line: `output source first last [rate=N]`.  first and
last are frame numbers in the source (last excluded, `-` = to the end).  A take
cut from a longer recording is written as 16-bit stereo; a whole file keeps its
own sample size.  rate=N rewrites the sample rate of a file whose header is
wrong (the 2012 viola recording is 96 kHz data tagged 44.1 kHz).  Only the
standard library is used, so the cut is the same on every host.
"""
import os, struct, sys


def read_aiff(path):
    data = open(path, 'rb').read()
    if data[:4] != b'FORM' or data[8:12] not in (b'AIFF', b'AIFC'):
        sys.exit(f'{path}: not an AIFF file')
    pos, comm, ssnd = 12, None, None
    while pos + 8 <= len(data):
        cid, size = data[pos:pos + 4], struct.unpack('>I', data[pos + 4:pos + 8])[0]
        body = data[pos + 8:pos + 8 + size]
        if cid == b'COMM':
            channels, frames, bits = struct.unpack('>hIh', body[:8])
            exp, mant = struct.unpack('>HQ', body[8:18])
            rate = round(mant * 2.0 ** ((exp & 0x7fff) - 16383 - 63))
            comm = channels, frames, bits, rate
        elif cid == b'SSND':
            offset = struct.unpack('>I', body[:4])[0]
            ssnd = body[8 + offset:]
        pos += 8 + size + (size & 1)
    if not comm or ssnd is None:
        sys.exit(f'{path}: no COMM or SSND chunk')
    channels, frames, bits, rate = comm
    if bits not in (16, 24) or channels not in (1, 2):
        sys.exit(f'{path}: {channels} channels of {bits} bits is not handled')
    return channels, bits // 8, rate, ssnd[:frames * channels * bits // 8]


def samples(raw, width):
    """Big-endian PCM to ints."""
    if width == 2:
        return list(struct.unpack(f'>{len(raw) // 2}h', raw))
    return [int.from_bytes(raw[i:i + 3], 'big', signed=True) for i in range(0, len(raw), 3)]


def write_wav(path, channels, width, rate, values):
    if width == 2:
        pcm = struct.pack(f'<{len(values)}h', *values)
    else:
        pcm = b''.join(v.to_bytes(3, 'little', signed=True) for v in values)
    fmt = struct.pack('<HHIIHH', 1, channels, rate, rate * channels * width, channels * width, 8 * width)
    with open(path, 'wb') as f:
        f.write(b'RIFF' + struct.pack('<I', 4 + 8 + len(fmt) + 8 + len(pcm)) + b'WAVE')
        f.write(b'fmt ' + struct.pack('<I', len(fmt)) + fmt)
        f.write(b'data' + struct.pack('<I', len(pcm)) + pcm)


def main():
    if len(sys.argv) != 4:
        sys.exit(__doc__)
    takes, src_dir, out_dir = sys.argv[1:]
    sources = {}
    for line in open(takes):
        line = line.split('#')[0].split()
        if not line:
            continue
        out, src, first, last, *opts = line
        opts = dict(o.split('=') for o in opts)
        if src not in sources:
            sources[src] = read_aiff(os.path.join(src_dir, src))
        channels, width, rate, raw = sources[src]
        frame = channels * width
        a = int(first)
        b = len(raw) // frame if last == '-' else int(last)
        cut = raw[a * frame:b * frame]
        rate = int(opts.get('rate', rate))
        dest = os.path.join(out_dir, out)
        os.makedirs(os.path.dirname(dest), exist_ok=True)
        if a == 0 and last == '-':
            write_wav(dest, channels, width, rate, samples(cut, width))
            continue
        v = samples(cut, width)
        if width == 3:
            v = [x >> 8 for x in v]          # 24 to 16 bits, rounding down
        if channels == 1:
            # Both channels at -3 dB, rounded as ffmpeg's mono upmix does: the
            # instruments were tuned and levelled on takes cut that way.
            v = [(x * 23170 + 16384) >> 15 for x in v for _ in (0, 1)]
        write_wav(dest, 2, 2, rate, v)


main()
