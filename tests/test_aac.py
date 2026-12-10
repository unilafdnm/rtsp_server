import socket
import struct
import subprocess
import time
from pathlib import Path


AAC_FILE = "media/audio_test.aac"


def read_reference_frames(path):
    data = Path(path).read_bytes()

    frames = []
    pos = 0

    while pos < len(data):
        h = data[pos:pos + 7]

        assert len(h) == 7
        assert h[0] == 0xff
        assert (h[1] & 0xf6) == 0xf0
        assert h[1] & 1
        assert h[2] >> 6 == 1
        assert (h[2] >> 2) & 15 == 4
        assert ((h[2] & 1) << 2 | h[3] >> 6) == 2
        assert h[6] & 3 == 0

        length = (
            ((h[3] & 3) << 11)
            | (h[4] << 3)
            | (h[5] >> 5)
        )

        assert length > 7
        assert pos + length <= len(data)

        frames.append(data[pos + 7:pos + length])

        pos += length

    return frames


def receive():
    sock = socket.socket(
        socket.AF_INET, socket.SOCK_DGRAM
    )

    sock.setsockopt(
        socket.SOL_SOCKET,
        socket.SO_RCVBUF,
        1024 * 1024
    )

    sock.bind(("127.0.0.1", 5008))
    sock.settimeout(0.1)

    packets = []
    times = []
    proc = None

    try:
        proc = subprocess.Popen([
            "./build/test_aac", AAC_FILE
        ])

        deadline = time.monotonic() + 18

        while time.monotonic() < deadline:
            try:
                packet = sock.recv(2048)

                packets.append(packet)
                times.append(time.monotonic())

            except socket.timeout:
                if proc.poll() is not None:
                    break

        assert proc.poll() == 0, "sender failed"

        return packets, times

    finally:
        if proc is not None and proc.poll() is None:
            proc.kill()
            proc.wait()

        sock.close()


def verify(packets, expected):
    assert expected, "empty AAC file"

    assert len(packets) == len(expected), \
        "AAC frame count mismatch"

    prev_seq = None
    prev_ts = None
    first_ssrc = None

    for packet, raw in zip(packets, expected):
        assert len(packet) > 16

        b0, b1, seq, ts, ssrc = struct.unpack(
            "!BBHII", packet[:12]
        )

        assert b0 == 0x80

        # Marker = 1, Payload Type = 97
        assert b1 == 0xe1

        if prev_seq is not None:
            assert seq == (prev_seq + 1) & 0xffff
            assert ts == (prev_ts + 1024) & 0xffffffff
            assert ssrc == first_ssrc
        else:
            first_ssrc = ssrc

        prev_seq = seq
        prev_ts = ts

        au_length, au_header = struct.unpack(
            "!HH", packet[12:16]
        )

        assert au_length == 16

        au_size = au_header >> 3
        au_index = au_header & 7

        assert au_index == 0
        assert au_size == len(packet) - 16

        # 验证 AAC Raw Data 完全一致
        assert packet[16:] == raw

    print("[PASS] RTP header")
    print("[PASS] sequence and timestamp")
    print("[PASS] AU Header")
    print(f"[PASS] {len(expected)} AAC frames identical")


if __name__ == "__main__":
    expected = read_reference_frames(AAC_FILE)

    packets, times = receive()

    verify(packets, expected)

    duration = times[-1] - times[0]

    target = (len(expected) - 1) * 1024 / 44100

    error = duration - target

    assert abs(error) <= 0.05, \
        f"timing error: {error:.3f}s"

    print(f"[PASS] paced delivery: {duration:.3f}s")
    print(f"[PASS] timing error: {error * 1000:.3f}ms")