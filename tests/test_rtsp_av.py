import socket
import struct
import time

from contextlib import ExitStack

URL = "rtsp://127.0.0.1:8554/test"


class Client:
    def __init__(self, stack):
        self.sock = stack.enter_context(
            socket.create_connection(
                ("127.0.0.1", 8554), timeout=2
            )
        )

        self.file = stack.enter_context(
            self.sock.makefile("rb")
        )

        self.cseq = 0
        self.rtp = {6: [], 8: []}

    def read_message(self):
        first = self.file.read(1)
        assert first, "connection closed"

        # RTP over TCP
        if first == b"$":
            channel, length = struct.unpack(
                "!BH", self.file.read(3)
            )

            packet = self.file.read(length)

            assert len(packet) == length
            assert channel in self.rtp

            self.rtp[channel].append(packet)

            return None

        # RTSP Response
        status = first + self.file.readline()

        headers = {}

        while True:
            line = self.file.readline()

            if line == b"\r\n":
                break

            assert line

            key, value = line.decode().split(":", 1)

            headers[key.lower()] = value.strip()

        length = int(headers.get("content-length", 0))

        body = self.file.read(length)

        assert len(body) == length

        return int(status.split()[1]), headers, body

    def request(self, method, path="", headers="",
                expected=200, prefix=b""):

        self.cseq += 1

        message = (
            f"{method} {URL}{path} RTSP/1.0\r\n"
            f"CSeq: {self.cseq}\r\n"
            f"{headers}\r\n"
        )

        self.sock.sendall(prefix + message.encode())

        while True:
            result = self.read_message()

            if result is not None:
                status, response, body = result

                assert status == expected, (
                    method, path, status, expected
                )

                assert int(response["cseq"]) == self.cseq

                return response, body


def verify_rtp(packets, pt):
    assert len(packets) >= 2

    previous = None

    for packet in packets:
        assert len(packet) > 12

        b0, b1, seq, ts, ssrc = struct.unpack(
            "!BBHII", packet[:12]
        )

        assert b0 == 0x80
        assert b1 & 127 == pt

        if previous is not None:
            prev_seq, prev_ts, prev_ssrc = previous

            assert seq == (prev_seq + 1) & 0xffff
            assert ssrc == prev_ssrc

            delta = (ts - prev_ts) & 0xffffffff

            if pt == 97:
                assert delta == 1024
            else:
                assert delta in (0, 3600)

        previous = seq, ts, ssrc


def drain_udp(sock):
    packets = []
    sock.setblocking(False)

    try:
        while True:
            packets.append(sock.recv(2048))

    except BlockingIOError:
        pass

    finally:
        sock.settimeout(2)

    return packets


def rtcp_frame(channel):
    ssrc = 0x12345678

    rr = struct.pack("!BBHI", 0x80, 201, 1, ssrc)

    sdes = (
        struct.pack("!BBHI", 0x81, 202, 3, ssrc)
        + b"\x01\x04test\x00\x00"
    )

    payload = rr + sdes

    return (
        b"$"
        + struct.pack("!BH", channel, len(payload))
        + payload
    )


def main():
    with ExitStack() as stack:
        # UDP 客户端的两个 RTP、两个 RTCP Socket
        sockets = []

        for port in range(5004, 5008):
            sock = stack.enter_context(
                socket.socket(socket.AF_INET,
                              socket.SOCK_DGRAM)
            )

            sock.setsockopt(
                socket.SOL_SOCKET,
                socket.SO_RCVBUF,
                1024 * 1024
            )

            sock.bind(("127.0.0.1", port))
            sock.settimeout(2)

            sockets.append(sock)

        video_udp = sockets[0]
        audio_udp = sockets[2]

        a = Client(stack)
        b = Client(stack)

        # 1. DESCRIBE
        _, sdp = b.request("DESCRIBE")

        assert b"m=video 0 RTP/AVP 96" in sdp
        assert b"m=audio 0 RTP/AVP 97" in sdp
        assert b"a=control:track0" in sdp
        assert b"a=control:track1" in sdp

        print("[PASS] dual-track SDP")

        # 2. UDP 双轨道 SETUP
        h, _ = a.request(
            "SETUP", "/track0",
            "Transport: RTP/AVP;unicast;"
            "client_port=5004-5005\r\n"
        )

        session_a = h["session"]

        h, _ = a.request(
            "SETUP", "/track1",
            f"Session: {session_a}\r\n"
            "Transport: RTP/AVP;unicast;"
            "client_port=5006-5007\r\n"
        )

        assert h["session"] == session_a

        print("[PASS] UDP dual-track SETUP")

        # 3. TCP 视频轨道 SETUP
        h, _ = b.request(
            "SETUP", "/track0",
            "Transport: RTP/AVP/TCP;unicast;"
            "interleaved=6-7\r\n"
        )

        session_b = h["session"]

        assert session_a != session_b

        sb = f"Session: {session_b}\r\n"

        # 4. 第二次 SETUP 缺少 Session
        b.request(
            "SETUP", "/track1",
            "Transport: RTP/AVP/TCP;unicast;"
            "interleaved=8-9\r\n",
            expected=454
        )

        # 5. 测试 TCP 通道冲突
        b.request(
            "SETUP", "/track1",
            sb + "Transport: RTP/AVP/TCP;unicast;"
            "interleaved=7-8\r\n",
            expected=461
        )

        print("[PASS] invalid Session and channel conflict")

        # 6. 正确建立 TCP 音频轨道
        h, _ = b.request(
            "SETUP", "/track1",
            sb + "Transport: RTP/AVP/TCP;unicast;"
            "interleaved=8-9\r\n"
        )

        assert h["session"] == session_b

        print("[PASS] TCP dual-track SETUP")

        # 7. 两个客户端同时播放
        sa = f"Session: {session_a}\r\n"

        a.request("PLAY", headers=sa)

        h, _ = b.request("PLAY", headers=sb)

        assert "/track0;" in h["rtp-info"]
        assert "/track1;" in h["rtp-info"]

        while min(map(len, b.rtp.values())) < 10:
            assert b.read_message() is None

        verify_rtp(b.rtp[6], 96)
        verify_rtp(b.rtp[8], 97)

        print("[PASS] dual-track RTP and RTP-Info")

        # 8. 两个 RTCP 通道及混合解析
        video_rtcp = rtcp_frame(7)
        audio_rtcp = rtcp_frame(9)

        b.sock.sendall(video_rtcp[:3])
        time.sleep(0.05)

        b.request(
            "OPTIONS",
            prefix=video_rtcp[3:] + audio_rtcp
        )

        print("[PASS] dual-track RTCP interleaved")

        # 9. 比较重叠期间的 UDP/TCP RTP 包
        video = drain_udp(video_udp)
        audio = drain_udp(audio_udp)

        assert video and audio

        assert set(b.rtp[6]).issubset(set(video))
        assert set(b.rtp[8]).issubset(set(audio))

        print("[PASS] UDP/TCP identical audio and video")

        # 10. TCP 客户端退出
        b.request("TEARDOWN", headers=sb)

        counts = [len(b.rtp[6]), len(b.rtp[8])]

        # 旧 Session 不应该继续有效
        b.request("PLAY", headers=sb, expected=454)

        assert counts == [
            len(b.rtp[6]), len(b.rtp[8])
        ]

        # UDP 客户端的两个轨道仍应继续发送
        drain_udp(video_udp)
        drain_udp(audio_udp)

        assert video_udp.recv(2048)[1] & 127 == 96
        assert audio_udp.recv(2048)[1] & 127 == 97

        print("[PASS] TCP TEARDOWN and UDP continues")

        # 11. UDP 客户端退出
        a.request("TEARDOWN", headers=sa)
        a.request("PLAY", headers=sa, expected=454)

        print("[PASS] Session cleanup")
        print("ALL AV TESTS PASSED")


if __name__ == "__main__":
    main()