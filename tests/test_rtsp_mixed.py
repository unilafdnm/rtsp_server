import socket
import struct
import time

URL = "rtsp://127.0.0.1:8554/test"


class Client:
    def __init__(self):
        self.sock = socket.create_connection(
            ("127.0.0.1", 8554), timeout=2
        )
        self.file = self.sock.makefile("rb")
        self.cseq = 0
        self.rtp = []

    def read_message(self):
        first = self.file.read(1)
        assert first, "TCP connection closed"

        # Interleaved 二进制帧
        if first == b"$":
            channel, length = struct.unpack(
                "!BH", self.file.read(3)
            )

            packet = self.file.read(length)

            assert len(packet) == length
            assert channel == 6
            assert len(packet) >= 12
            assert packet[0] >> 6 == 2

            self.rtp.append(packet)
            return None

        # RTSP 响应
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
        assert len(self.file.read(length)) == length

        assert status.startswith(b"RTSP/1.0 200"), status
        return headers

    def request(self, method, path="", headers="", prefix=b""):
        self.cseq += 1

        message = (
            f"{method} {URL}{path} RTSP/1.0\r\n"
            f"CSeq: {self.cseq}\r\n"
            f"{headers}\r\n"
        )

        self.sock.sendall(prefix + message.encode())

        while True:
            response = self.read_message()

            if response is not None:
                assert int(response["cseq"]) == self.cseq
                return response

    def close(self):
        self.file.close()
        self.sock.close()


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


def main():
    udp = socket.socket(socket.AF_INET, socket.SOCK_DGRAM)
    rtcp = socket.socket(socket.AF_INET, socket.SOCK_DGRAM)

    a = None
    b = None

    try:
        udp.setsockopt(
            socket.SOL_SOCKET,
            socket.SO_RCVBUF,
            1024 * 1024
        )

        udp.bind(("127.0.0.1", 5004))
        rtcp.bind(("127.0.0.1", 5005))

        a = Client()
        b = Client()

        # 1. UDP SETUP
        result = a.request(
            "SETUP", "/track0",
            "Transport: RTP/AVP;unicast;"
            "client_port=5004-5005\r\n"
        )
        session_a = result["session"]

        # 2. TCP SETUP，故意使用通道 6、7
        result = b.request(
            "SETUP", "/track0",
            "Transport: RTP/AVP/TCP;unicast;"
            "interleaved=6-7\r\n"
        )
        session_b = result["session"]

        assert "interleaved=6-7" in result["transport"]
        assert session_a != session_b

        # 3. 两个客户端同时播放
        a.request("PLAY", headers=f"Session: {session_a}\r\n")
        b.request("PLAY", headers=f"Session: {session_b}\r\n")

        while len(b.rtp) < 10:
            b.read_message()

        print("[PASS] UDP/TCP PLAY")

        # 4. 构造 RTCP RR + SDES
        ssrc = 0x12345678

        rr = struct.pack("!BBHI", 0x80, 201, 1, ssrc)

        sdes = (
            struct.pack("!BBHI", 0x81, 202, 3, ssrc)
            + b"\x01\x04test\x00\x00"
        )

        payload = rr + sdes

        frame = (
            b"$"
            + struct.pack("!BH", 7, len(payload))
            + payload
        )

        # 分段发送，模拟半包
        b.sock.sendall(frame[:3])
        time.sleep(0.05)

        b.sock.sendall(frame[3:8])
        time.sleep(0.05)

        # 剩余 RTCP 数据与 OPTIONS 一起发送
        b.request("OPTIONS", prefix=frame[8:])

        print("[PASS] fragmented RTCP and OPTIONS")

        # 5. 比较 UDP 和 TCP 收到的原始 RTP 包
        udp_packets = drain_udp(udp)

        assert udp_packets
        assert set(b.rtp).issubset(set(udp_packets))

        print("[PASS] identical RTP packets")

        # 6. TCP 客户端停止播放
        b.request(
            "TEARDOWN",
            headers=f"Session: {session_b}\r\n"
        )

        count = len(b.rtp)

        # 清理之前积压的 UDP 数据
        drain_udp(udp)

        # UDP 客户端应继续收到新数据
        packet = udp.recv(2048)
        assert len(packet) >= 12

        b.request("OPTIONS")
        assert len(b.rtp) == count

        print("[PASS] TCP TEARDOWN")
        print("[PASS] UDP continues after TCP TEARDOWN")

        a.request(
            "TEARDOWN",
            headers=f"Session: {session_a}\r\n"
        )

        print("ALL MIXED TRANSPORT TESTS PASSED")

    finally:
        if a is not None:
            a.close()

        if b is not None:
            b.close()

        udp.close()
        rtcp.close()


if __name__ == "__main__":
    main()