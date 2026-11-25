#!/usr/bin/env python3
"""Pull the audio out of a CRI Sofdec .sfd movie (MPEG-1 PS).

The movies carry one AIX stream (id 0xC1): AIXP chunks interleaving several
ADX layers. Each layer is written as its own .adx, which ffmpeg decodes.

usage: sfd_audio.py MOVIE.sfd OUT_PREFIX   -> OUT_PREFIX0.adx, OUT_PREFIX1.adx...
"""
import struct
import sys


def payload(pkt):
    """Skip an MPEG-1 PES header: stuffing, STD buffer size, PTS/DTS."""
    i = 0
    while pkt[i] == 0xFF:
        i += 1
    if pkt[i] & 0xC0 == 0x40:
        i += 2
    i += {0x20: 5, 0x30: 10}.get(pkt[i] & 0xF0, 1)
    return pkt[i:]


def audio(data, stream=0xC1):
    out = bytearray()
    i = 0
    while True:
        i = data.find(b"\0\0\1", i)
        if i < 0 or i + 4 > len(data):
            return bytes(out)
        sid = data[i + 3]
        if sid == 0xBA:  # MPEG-1 pack header
            i += 12
        elif sid == 0xB9:
            i += 4
        elif sid >= 0xBB:
            n = struct.unpack_from(">H", data, i + 4)[0]
            if sid == stream:
                out += payload(data[i + 6:i + 6 + n])
            i += 6 + n
        else:
            i += 3


def aix_layers(a):
    assert a[:4] == b"AIXF", "not an AIX stream"
    layers = {}
    i = 0
    while i + 8 <= len(a):
        tag = a[i:i + 4]
        n = struct.unpack_from(">I", a, i + 4)[0]
        if tag == b"AIXP":  # layer, layer count, size, 4 unknown, ADX data
            layers.setdefault(a[i + 8], bytearray()).extend(a[i + 16:i + 8 + n])
        i += 8 + n
    return [bytes(layers[k]) for k in sorted(layers)]


if __name__ == "__main__":
    with open(sys.argv[1], "rb") as f:
        layers = aix_layers(audio(f.read()))
    for k, adx in enumerate(layers):
        assert adx[:2] == b"\x80\x00", f"layer {k} has no ADX header"
        with open(f"{sys.argv[2]}{k}.adx", "wb") as f:
            f.write(adx)
