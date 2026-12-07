import re
import select
import socket
import struct
import subprocess
import time
from pathlib import Path


def reference_aus(path):
    aus = []
    for nal in re.split(rb'\x00{2,}\x01', Path(path).read_bytes())[1:]:
        nal = nal.rstrip(b'\x00')
        assert nal, 'empty source NALU'
        if nal[0] & 31 == 9:
            aus.append([])
        assert aus, 'source must start with AUD'
        aus[-1].append(nal)
    assert len(aus) == 75, f'expected 75 AU, got {len(aus)}'
    return aus


def receive():
    sockets = [socket.socket(socket.AF_INET, socket.SOCK_DGRAM) for _ in range(2)]
    packets = [[], []]
    times = [[], []]
    proc = None
    try:
        for s, port in zip(sockets, (5004, 5006)):
            s.setsockopt(socket.SOL_SOCKET, socket.SO_RCVBUF, 1024 * 1024)
            s.bind(('127.0.0.1', port))
        proc = subprocess.Popen(['./test_media', 'media_test.h264'])
        deadline = time.monotonic() + 8
        while time.monotonic() < deadline:
            ready, _, _ = select.select(sockets, [], [], 0.1)
            for s in ready:
                i = sockets.index(s)
                packet, _ = s.recvfrom(2048)
                packets[i].append(packet)
                times[i].append(time.monotonic())
            if not ready and proc.poll() is not None:
                break
        assert proc.poll() == 0, 'sender failed or timed out'
        return packets, times
    finally:
        if proc is not None and proc.poll() is None:
            proc.kill()
            proc.wait()
        for s in sockets:
            s.close()


def verify(packets, expected):
    assert packets, 'no RTP received'
    aus, au = [], []
    frag = None
    prev_seq = None
    first_ts = None
    first_ssrc = None
    fu_count = 0
    for packet in packets:
        assert 13 <= len(packet) <= 1412, 'invalid RTP length'
        b0, b1, seq, ts, ssrc = struct.unpack('!BBHII', packet[:12])
        assert b0 == 0x80 and b1 & 127 == 96, 'invalid RTP header'
        if prev_seq is not None:
            assert seq == (prev_seq + 1) & 0xffff, 'sequence gap'
        else:
            first_ts, first_ssrc = ts, ssrc
        prev_seq = seq
        assert ssrc == first_ssrc, 'SSRC changed'
        assert ts == (first_ts + len(aus) * 3600) & 0xffffffff, 'timestamp error'
        p = packet[12:]
        typ = p[0] & 31
        if 1 <= typ <= 23:
            assert frag is None, 'unfinished FU-A'
            au.append(p)
        else:
            assert typ == 28 and len(p) >= 3, 'invalid FU-A'
            start, end = bool(p[1] & 128), bool(p[1] & 64)
            assert not (p[1] & 32) and not (start and end), 'invalid FU header'
            header = (p[0] & 224) | (p[1] & 31)
            assert 1 <= (header & 31) <= 23, 'invalid original NAL type'
            if start:
                assert frag is None, 'duplicate FU start'
                frag = bytearray([header])
            assert frag is not None and frag[0] == header, 'FU fragment mismatch'
            frag.extend(p[2:])
            if end:
                au.append(bytes(frag))
                frag = None
                fu_count += 1
        if b1 & 128:
            assert frag is None and au, 'invalid marker'
            aus.append(au)
            au = []
    assert frag is None and not au, 'truncated stream'
    assert aus == expected, 'AU count or NAL bytes differ'
    assert fu_count > 0, 'test did not exercise FU-A'
    return aus, fu_count


if __name__ == '__main__':
    expected = reference_aus('media_test.h264')
    packets, times = receive()
    a, b = packets
    assert a and b, 'missing UDP stream'
    assert a == b, 'client packet streams differ'
    print('[PASS] both UDP clients receive identical RTP packets')
    aus, fu = verify(a, expected)
    print('[PASS] sequence, timestamp, SSRC, PT and marker')
    print(f'[PASS] {len(aus)} AU and {fu} FU-A NALU reconstructed')
    elapsed = times[0][-1] - times[0][0]
    assert 2.3 <= elapsed <= 4.5, f'bad sending duration: {elapsed:.3f}s'
    print(f'[PASS] paced RTP delivery: {elapsed:.3f}s')
    Path('received.h264').write_bytes(b''.join(b'\x00\x00\x00\x01' + n for au in aus for n in au))
    print('ALL MEDIA TESTS PASSED')
