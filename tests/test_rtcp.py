#!/usr/bin/env python3
"""RTSP/RTCP integration acceptance for unilafdnm/rtsp_server.
Run from repository root: python3 tests/test_rtcp.py
Requires Linux, FFmpeg (libx264 and AAC), stdbuf, a free TCP port 8554.
The test starts and stops only its own server; no repository source is modified.
"""
import argparse
import collections
import pathlib
import re
import select
import shutil
import socket
import struct
import subprocess
import tempfile
import time

HOST = '127.0.0.1'
PORT = 8554
URL = f'rtsp://{HOST}:{PORT}/test'
MASK = 0xffffffff
RATES = (90000, 44100)
NTP_EPOCH = 2208988800


def check(condition, message):
    if not condition:
        raise AssertionError(message)


def sdes(ssrc, cname):
    body = struct.pack('!I', ssrc) + bytes((1, len(cname))) + cname + b'\0'
    body += b'\0' * (-len(body) % 4)
    return struct.pack('!BBH', 0x81, 202, len(body)//4) + body


def rr(reporter, source, lsr, received_at, track):
    # Encode -2 as a signed 24-bit value; fraction lost = 25%.
    # Synthetic RR: leave a 5ms margin for server millisecond quantization.
    # This tests the RTT calculation path, not actual network latency.
    delay = int(max(0.0, time.monotonic() - received_at - 0.005)*65536) if lsr else 0
    body = (struct.pack('!II', reporter, source) + b'\x40\xff\xff\xfe' +
            struct.pack('!IIII', 100, RATES[track]//100, lsr, delay))
    return struct.pack('!BBH', 0x81, 201, len(body)//4) + body + sdes(reporter, b'test-client')


def frame(channel, packet):
    return b'$' + struct.pack('!BH', channel, len(packet)) + packet


def parse_sr(data):
    check(len(data) >= 28, 'short SR')
    flags, typ, length = struct.unpack_from('!BBH', data)
    check((flags, typ, length) == (0x80, 200, 6), 'unexpected SR header')
    ssrc, sec, frac, ts, count, octets = struct.unpack_from('!6I', data, 4)
    check(len(data) >= 40, 'missing SDES')
    flags, typ, length = struct.unpack_from('!BBH', data, 28)
    check((flags, typ) == (0x81, 202), 'invalid SDES header')
    end = 28 + (length+1)*4
    check(end == len(data), 'compound length mismatch')
    check(struct.unpack_from('!I', data, 32)[0] == ssrc, 'SDES SSRC mismatch')
    kind, size = data[36:38]
    check(kind == 1 and size and 38+size < end, 'invalid CNAME item')
    cname = data[38:38+size]
    check(all(x == 0 for x in data[38+size:end]), 'missing SDES END/padding')
    return dict(ssrc=ssrc, ntp=sec+frac/2**32-NTP_EPOCH,
                lsr=((sec<<16)|(frac>>16)) & MASK, ts=ts, count=count,
                octets=octets, cname=cname, received=time.monotonic())


def rtp_info(data, track):
    check(len(data) > 12 and data[0] == 0x80, 'unexpected RTP header')
    check((data[1]&127) == (96,97)[track], 'unexpected payload type')
    return struct.unpack_from('!HII', data, 2)  # seq, ts, ssrc


class Client:
    def __init__(self, hub):
        self.hub = hub
        self.sock = socket.create_connection((HOST, PORT), timeout=2)
        self.buf = bytearray()
        self.cseq = 0
        self.responses = collections.deque()
        self.rtp = [[], []]
        self.sr = [[], []]
        hub.readers[self.sock] = self.read

    def read(self, data):
        self.buf.extend(data)
        while self.buf:
            if self.buf[0] == 36:
                if len(self.buf) < 4:
                    return
                ch, size = struct.unpack_from('!BH', self.buf, 1)
                if len(self.buf) < 4+size:
                    return
                packet = bytes(self.buf[4:4+size])
                del self.buf[:4+size]
                check(ch in (6,7,8,9), f'unexpected channel {ch}')
                track = (ch-6)//2
                if ch % 2:
                    report = parse_sr(packet)
                    # On the ordered TCP byte stream, all RTP queued before SR
                    # must already have been parsed by this receiver.
                    packets = self.rtp[track]
                    check(report['count'] == len(packets), 'TCP SR packet count mismatch')
                    check(report['octets'] == sum(len(p)-12 for p in packets), 'TCP SR octet count mismatch')
                    self.sr[track].append(report)
                else:
                    rtp_info(packet, track)
                    self.rtp[track].append(packet)
                continue
            end = self.buf.find(b'\r\n\r\n')
            if end < 0:
                return
            lines = self.buf[:end].decode('ascii').split('\r\n')
            headers = {k.lower(): v.strip() for k,v in (line.split(':',1) for line in lines[1:])}
            size = int(headers.get('content-length','0'))
            total = end+4+size
            if len(self.buf) < total:
                return
            body = bytes(self.buf[end+4:total])
            del self.buf[:total]
            self.responses.append((int(lines[0].split()[1]), headers, body))

    def request(self, method, path='', session=None, transport=None, expected=200, prefix=b''):
        self.cseq += 1
        request = f'{method} {URL}{path} RTSP/1.0\r\nCSeq: {self.cseq}\r\n'
        if session is not None:
            request += f'Session: {session}\r\n'
        if transport is not None:
            request += f'Transport: {transport}\r\n'
        self.sock.sendall(prefix+request.encode()+b'\r\n')
        self.hub.until(lambda: bool(self.responses), 2, f'{method} response')
        status, headers, body = self.responses.popleft()
        check(status == expected, f'{method}: expected {expected}, got {status}')
        check(int(headers['cseq']) == self.cseq, 'CSeq mismatch')
        return headers, body

    def close(self):
        self.hub.readers.pop(self.sock, None)
        self.sock.close()


class Hub:
    def __init__(self):
        self.readers = {}
        self.clients = []
        self.udp = []

    def client(self):
        c = Client(self)
        self.clients.append(c)
        return c

    def pair(self):
        # Bind an even/odd pair; never assume client ports are free.
        for port in range(25000, 40000, 2):
            a = socket.socket(socket.AF_INET, socket.SOCK_DGRAM)
            b = socket.socket(socket.AF_INET, socket.SOCK_DGRAM)
            try:
                a.bind((HOST, port))
                b.bind((HOST, port+1))
            except OSError:
                a.close(); b.close()
                continue
            for s in (a,b):
                s.setsockopt(socket.SOL_SOCKET, socket.SO_RCVBUF, 1024*1024)
                self.udp.append(s)
            return a,b
        raise RuntimeError('no free UDP port pair')

    def step(self, seconds):
        ready, _, _ = select.select(list(self.readers), [], [], max(0, seconds))
        for s in ready:
            data = s.recv(65536)
            check(bool(data), 'unexpected closed socket/empty datagram')
            self.readers[s](data)

    def until(self, condition, seconds, description):
        end = time.monotonic()+seconds
        while not condition():
            remaining = end-time.monotonic()
            check(remaining > 0, f'timeout: {description}')
            self.step(min(0.05, remaining))

    def pump(self, seconds):
        end = time.monotonic()+seconds
        while time.monotonic() < end:
            self.step(min(0.05, max(0,end-time.monotonic())))

    def close(self):
        for c in self.clients:
            c.close()
        for s in self.udp:
            s.close()
        self.readers.clear()


def setup_tcp(c):
    h,_ = c.request('SETUP','/track0',transport='RTP/AVP/TCP;unicast;interleaved=6-7')
    session = h['session']
    c.request('SETUP','/track1',transport='RTP/AVP/TCP;unicast;interleaved=8-9',expected=454)
    c.request('SETUP','/track1',session=session,
              transport='RTP/AVP/TCP;unicast;interleaved=7-8',expected=461)
    c.request('SETUP','/track1',session=session,
              transport='RTP/AVP/TCP;unicast;interleaved=8-9')
    return session


def verify_series(packets, reports, track, udp):
    check(len(reports) >= 2 and packets, 'missing media/SR')
    info = [rtp_info(p, track) for p in packets]
    seq0, ts0, ssrc = info[0]
    for i,(seq,ts,source) in enumerate(info):
        check(seq == (seq0+i)&0xffff and source == ssrc, 'RTP loss/SSRC mismatch in loopback')
        if i:
            step = (ts-info[i-1][1])&MASK
            check(step in ((0,3600) if track == 0 else (1024,)), 'invalid RTP timestamp increment')
    for report in reports:
        check(report['ssrc'] == ssrc and report['count'] > 0, 'SR SSRC/count mismatch')
        check(abs(report['ntp']-time.time()) < 20, 'SR wall-clock timestamp invalid')
        if udp:
            # UDP RTP and RTCP use different sockets. Check prefix after
            # capture, not ordering between their delivery events.
            n = report['count']
            check(n <= len(packets), 'UDP SR reports more RTP than captured')
            check(report['octets'] == sum(len(p)-12 for p in packets[:n]), 'UDP SR octet count mismatch')
        last = info[report['count']-1][1]
        distance = ((report['ts']-last+2**31)&MASK)-2**31
        check(abs(distance/RATES[track]) < 0.20, 'SR and transmitted RTP timeline differ by >= 200ms')
    a,b = reports[:2]
    delta_ntp = b['ntp']-a['ntp']
    delta_rtp = ((b['ts']-a['ts'])&MASK)/RATES[track]
    check(1.5 < delta_ntp < 2.8, 'unexpected SR interval')
    check(abs(delta_rtp-delta_ntp) < 0.01, 'NTP/RTP mapping slope mismatch')
    return a['ntp']-((a['ts']-ts0)&MASK)/RATES[track]


def acceptance(proc, log):
    hub = Hub()
    fd_dir = pathlib.Path(f'/proc/{proc.pid}/fd')
    baseline = len(list(fd_dir.iterdir()))
    try:
        a,b = hub.client(),hub.client()
        _,body = a.request('DESCRIBE')
        check(b'H264/90000' in body and b'MPEG4-GENERIC/44100' in body, 'unexpected SDP')
        udp_rtp, udp_sr, udp_ports, udp_sockets = [[],[]],[[],[]],[],[]
        sa = None
        for track in range(2):
            r,s = hub.pair()
            udp_sockets.append(s)
            hub.readers[r] = lambda data,i=track: udp_rtp[i].append(data)
            hub.readers[s] = lambda data,i=track: udp_sr[i].append(parse_sr(data))
            p = r.getsockname()[1]
            h,_ = a.request('SETUP',f'/track{track}',session=sa,
                            transport=f'RTP/AVP;unicast;client_port={p}-{p+1}')
            sa = h['session']
            m = re.search(r'server_port=(\d+)-(\d+)',h['transport'])
            check(m and int(m[2]) == int(m[1])+1,'invalid UDP port pair')
            udp_ports.append(int(m[2]))
        sb = setup_tcp(b)
        check(sa != sb, 'sessions not independent')
        print('[PASS] dual-track SETUP, independent sessions, channel conflict',flush=True)
        a.request('PLAY',session=sa); b.request('PLAY',session=sb)
        hub.until(lambda: all(len(x)>=2 for x in udp_sr+b.sr), 7, 'two SRs on each UDP/TCP track')
        hub.pump(0.10)
        print('[PASS] UDP/TCP dual-track periodic SR + SDES', flush=True)
        origins = [verify_series(udp_rtp[i],udp_sr[i],i,True) for i in range(2)]
        for i in range(2):
            verify_series(b.rtp[i],b.sr[i],i,False)
            by_seq = {rtp_info(p,i)[0]:p for p in udp_rtp[i]}
            overlap = [p for p in b.rtp[i] if rtp_info(p,i)[0] in by_seq]
            check(len(overlap)>10 and all(by_seq[rtp_info(p,i)[0]]==p for p in overlap),'shared RTP mismatch')
        cnames = {x['cname'] for group in udp_sr+b.sr for x in group}
        check(len(cnames)==1,'inconsistent audio/video CNAME')
        check(abs(origins[0]-origins[1])<0.05,'audio/video nominal origins differ >=50ms')
        print('[PASS] SSRC/CNAME, RTP counts, octets, shared data, short-run NTP/RTP mapping',flush=True)
        print(f'       nominal A/V origin difference: {abs(origins[0]-origins[1])*1000:.2f}ms',flush=True)

        # Use the *first* SR after a newer one exists to exercise history.
        for i in range(2):
            u,t = udp_sr[i][0],b.sr[i][0]
            udp_sockets[i].sendto(rr(1100+i,u['ssrc'],u['lsr'],u['received'],i),(HOST,udp_ports[i]))
            pkt = frame(7+2*i,rr(1200+i,t['ssrc'],t['lsr'],t['received'],i))
            b.sock.sendall(pkt[:3]); hub.pump(0.01); b.sock.sendall(pkt[3:])
        # Unknown LSR, no LSR, wrong SSRC, invalid body, wrong UDP source port.
        u = udp_sr[0][0]
        t = b.sr[0][0]
        unknown = (t['lsr']+12345)&MASK or 1
        if any(x['lsr']==unknown for x in b.sr[0]):
            unknown = (unknown+1)&MASK or 1
        b.sock.sendall(frame(7,rr(1300,t['ssrc'],unknown,time.monotonic(),0)))
        b.sock.sendall(frame(7,rr(1301,t['ssrc'],0,time.monotonic(),0)))
        b.sock.sendall(frame(7,rr(1302,t['ssrc']^0x80000000,t['lsr'],t['received'],0)))
        bad = struct.pack('!BBHI',0x81,201,7,1303)
        b.sock.sendall(frame(7,bad))
        with socket.socket(socket.AF_INET,socket.SOCK_DGRAM) as rogue:
            rogue.sendto(rr(1304,u['ssrc'],u['lsr'],u['received'],0),(HOST,udp_ports[0]))
        b.request('OPTIONS')  # control messages still work after fragmented/malformed RTCP
        hub.pump(0.25)
        lines = log.read_text(errors='replace')
        def report_line(reporter):
            return next((l for l in lines.splitlines() if re.search(rf'\breporter={reporter}\b',l)), '')
        for reporter in (1100,1101,1200,1201):
            line = report_line(reporter)
            check('loss=25.00%' in line and 'cumulativeLost=-2' in line and 'jitter=10.00ms' in line,f'RR metrics wrong/missing: {reporter}: {line}')
            m = re.search(r'\brtt=([0-9.]+)ms',line)
            check(m and 0<=float(m[1])<1000,f'RTT not valid on loopback: {line}')
        for reporter in (1300,1301):
            check('rtt=N/A' in report_line(reporter),f'unknown/zero LSR accepted: {reporter}')
        for reporter in (1302,1303,1304):
            check(not report_line(reporter),f'invalid RR accepted: {reporter}')
        print('[PASS] UDP/TCP RR, older LSR, signed loss, jitter, RTT, invalid feedback filters',flush=True)

        # Stop one client. Keep the other playing long enough to see another SR.
        b.request('TEARDOWN',session=sb)
        b.request('PLAY',session=sb,expected=454)
        before = [len(x) for x in b.rtp+b.sr]
        udp_before = [len(x) for x in udp_rtp+udp_sr]
        hub.pump(2.3)
        check(before==[len(x) for x in b.rtp+b.sr],'TCP media/RTCP continued after TEARDOWN')
        check(all(len(x)>n for x,n in zip(udp_rtp+udp_sr,udp_before)),'other client stopped')
        print('[PASS] TCP TEARDOWN stops timer/media; UDP client continues',flush=True)
        # Re-SETUP on same TCP connection while UDP keeps media timeline alive.
        b.rtp = [[],[]]; b.sr = [[],[]]
        sb2 = setup_tcp(b)
        b.request('PLAY',session=sb2)
        hub.until(lambda: all(b.sr),4,'SR after new SETUP/PLAY')
        old = t
        b.sock.sendall(frame(7,rr(1400,old['ssrc'],old['lsr'],old['received'],0)))
        b.request('OPTIONS'); hub.pump(0.15)
        check(any('reporter=1400 ' in l and 'rtt=N/A' in l for l in log.read_text(errors='replace').splitlines()),'previous session LSR not cleared')
        b.request('TEARDOWN',session=sb2)
        a.request('TEARDOWN',session=sa)
        hub.pump(0.15)  # let already-transmitted UDP datagrams drain
        stopped = [len(x) for x in udp_rtp+udp_sr+b.rtp+b.sr]
        hub.pump(2.3)
        check(stopped==[len(x) for x in udp_rtp+udp_sr+b.rtp+b.sr],'media or SR continued after both TEARDOWN')
        check(proc.poll() is None,'server exited unexpectedly')
        print('[PASS] new session resets SR history; both timers stop',flush=True)
        check(len(list(fd_dir.iterdir()))==baseline+2,'UDP sockets not released after TEARDOWN')
        # Disconnect during an active UDP session, without TEARDOWN.
        r,s = hub.pair(); rtp_after=[]; sr_after=[]
        hub.readers[r]=rtp_after.append
        hub.readers[s]=lambda data: sr_after.append(parse_sr(data))
        p = r.getsockname()[1]
        h,_ = a.request('SETUP','/track0',transport=f'RTP/AVP;unicast;client_port={p}-{p+1}')
        a.request('PLAY',session=h['session'])
        hub.until(lambda: bool(sr_after),4,'SR before abrupt disconnect')
        a.close(); b.close()
        hub.until(lambda: len(list(fd_dir.iterdir()))==baseline,3,'FD release after TCP disconnect')
        hub.pump(0.15)
        final_counts=(len(rtp_after),len(sr_after))
        hub.pump(2.3)
        check(final_counts==(len(rtp_after),len(sr_after)),'abrupt disconnect left active RTP/RTCP timer')
        print('[PASS] active disconnect releases UDP sockets, connection FDs and timer',flush=True)
    finally:
        hub.close()


def make_media(directory):
    video = directory/'video.h264'; audio = directory/'audio.aac'
    subprocess.run(['ffmpeg','-v','error','-y','-f','lavfi','-i','testsrc2=size=320x240:rate=25',
                    '-t','25','-c:v','libx264','-preset','ultrafast','-pix_fmt','yuv420p','-bf','0',
                    '-g','25','-x264-params','aud=1:repeat-headers=1','-f','h264',str(video)],check=True)
    subprocess.run(['ffmpeg','-v','error','-y','-f','lavfi','-i','sine=frequency=1000:sample_rate=44100',
                    '-t','25','-c:a','aac','-ac','1','-b:a','64k','-f','adts',str(audio)],check=True)
    # Derive profile-level-id from actual Annex-B SPS bytes (exclude NAL header).
    units = re.split(b'\x00\x00\x00\x01|\x00\x00\x01',video.read_bytes())
    sps = next((n for n in units if len(n)>=4 and n[0]&31==7),None)
    check(sps is not None,'generated video has no SPS')
    return video,sps[1:4].hex().upper(),audio


def self_test():
    # Known wire-format vectors, independent of running server.
    src=0x12345678; sec=NTP_EPOCH+100; frac=0x80000000
    raw=struct.pack('!BBH6I',0x80,200,6,src,sec,frac,90000,10,500)+sdes(src,b'example')
    parsed=parse_sr(raw)
    check(parsed['ssrc']==src and parsed['ntp']==100.5 and parsed['lsr']==((sec<<16)|0x8000)&MASK,'SR vector')
    packet=rr(123,src,0,time.monotonic(),0)
    check(struct.unpack_from('!BBHII',packet)==(0x81,201,7,123,src),'RR vector')
    check(packet[12:16]==b'\x40\xff\xff\xfe' and struct.unpack_from('!I',packet,20)[0]==900,'RR fields')
    with tempfile.TemporaryDirectory() as d:
        v,p,a=make_media(pathlib.Path(d));check(v.stat().st_size and a.stat().st_size and len(p)==6,'fixture generation')
    print('SELF TEST PASSED (wire vectors + generated media; not server integration)')


def main():
    parser=argparse.ArgumentParser(description=__doc__)
    parser.add_argument('--server',default='build/rtsp_server')
    parser.add_argument('--self-test',action='store_true')
    parser.add_argument('--log',default='rtcp_server_test.log')
    args=parser.parse_args()
    if args.self_test:
        self_test();return
    server=pathlib.Path(args.server).resolve(); log=pathlib.Path(args.log).resolve()
    check(server.is_file(),f'build server first: {server}')
    check(shutil.which('ffmpeg') and shutil.which('stdbuf'),'FFmpeg and stdbuf required')
    # Refuse to interact with any server already listening on the fixed port.
    with socket.socket(socket.AF_INET,socket.SOCK_STREAM) as probe:
        probe.settimeout(0.2)
        check(probe.connect_ex((HOST,PORT))!=0,'port 8554 already in use; stop your test server first')
    with tempfile.TemporaryDirectory(prefix='rtcp-test-') as d:
        video,profile,audio=make_media(pathlib.Path(d))
        with log.open('w') as output:
            proc=subprocess.Popen(['stdbuf','-oL','-eL',str(server),str(video),profile,str(audio)],stdout=output,stderr=subprocess.STDOUT)
            try:
                end=time.monotonic()+5
                while 'RTSP Server started:' not in log.read_text(errors='replace'):
                    check(proc.poll() is None,'server exited during startup')
                    check(time.monotonic()<end,'server startup timeout')
                    time.sleep(0.02)
                acceptance(proc,log)
                print('ALL RTCP INTEGRATION TESTS PASSED')
            except Exception:
                print(f'FAIL: inspect server log: {log}',flush=True)
                raise
            finally:
                if proc.poll() is None:
                    proc.terminate()
                    try: proc.wait(timeout=3)
                    except subprocess.TimeoutExpired: proc.kill();proc.wait()
                print(f'Server log: {log}',flush=True)


if __name__=='__main__':
    main()
