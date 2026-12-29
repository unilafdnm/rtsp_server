#!/usr/bin/env python3
"""B2 A/B benchmark: B1 vs B1+B2, Linux/Python 3.10+.
Default B1 ref HEAD (valid only if B2 changes are uncommitted), B2 working tree.
If B2 is committed, specify --before-ref B1_COMMIT or --before-dir.
Default 2000 sessions, three AB/BA/AB pairs, shared media and receiver groups.
--diagnostic: separate instrumented comparison; counts libc call sites via GNU
linker --wrap, no root/perf/strace needed; do not compare diagnostic CPU to normal.
No repository writes, external traffic, or RR. Requires CMake/C++/FFmpeg.
Offline checks: python3 ~/rtsp_b2.py --self-test
"""
import random
import statistics
import tarfile
import io
import argparse
import asyncio as aio
import csv
import hashlib
import json
import math
import multiprocessing as mp
import os
import platform
import re
import shutil
import socket
import struct
import subprocess as sp
import sys
import tempfile
import time
from pathlib import Path

HOST, PORT = "127.0.0.1", 8554
URL = f"rtsp://{HOST}:{PORT}/test"
clock = time.monotonic
RTP = struct.Struct("!BBHII")
AUDIO_RATE = 44100 / 1024
VERSION = "B2.0"
LEVELS = (2000,)
ADMISSION = 4096
OPTIONS_SPAN = 1.90  # minimum 100 ms guard before the last deadline, unchanged 2s period


def check(ok, msg):
    if not ok:
        raise ValueError(msg)


def write_json(path, obj):
    path.write_text(json.dumps(obj, indent=2, ensure_ascii=False) + "\n", encoding="utf-8")


def pctl(values, p):
    if not values:
        return None
    return round(sorted(values)[max(0, math.ceil(len(values) * p) - 1)], 3)


class Track:
    """Fixed format of this project: PT 96 H264 25 fps, PT 97 AAC 44100."""
    def __init__(self, pt, duration):
        self.pt, self.duration = pt, duration
        self.seq = self.ts = self.ssrc = self.last = None
        self.marker = False
        self.bins = [0] * duration
        self.total = self.gaps = self.bad_ts = self.nbytes = 0
        self.max_gap = 0.0
        self.rtcp = 0

    def feed(self, data, elapsed):
        check(len(data) > 12, "short RTP")
        flags, b, seq, ts, ssrc = RTP.unpack_from(data)
        check(flags == 128 and b & 127 == self.pt, "unexpected RTP header or PT")
        mark = bool(b & 128)
        if self.pt == 97:
            check(mark and len(data) > 16 and data[12:14] == b"\0\x10" and
                  (int.from_bytes(data[14:16], "big") >> 3) == len(data)-16,
                  "bad AAC AU header")
        if self.seq is not None:
            check(self.ssrc == ssrc, "SSRC changed")
            if (seq - self.seq) & 65535 != 1:
                self.gaps += 1
            step = 1024 if self.pt == 97 else (3600 if self.marker else 0)
            if (ts - self.ts) & 0xffffffff != step:
                self.bad_ts += 1
        self.seq, self.ts, self.ssrc, self.marker = seq, ts, ssrc, mark
        active = 0 <= elapsed < self.duration
        if active:
            self.nbytes += len(data)
        if mark:
            self.total += 1
            if active:
                self.bins[int(elapsed)] += 1
                self.max_gap = max(self.max_gap, elapsed - (self.last or 0.0))
                self.last = elapsed

    def pause_ms(self):
        return round(max(self.max_gap, self.duration - (self.last or 0.0)) * 1000, 2)


class Peer(aio.Protocol):
    """One independent control connection, two RTP tracks and two RTCP channels."""
    def __init__(self, index, window, duration):
        self.index, self.window, self.duration = index, window, duration
        self.tracks = [Track(96, duration), Track(97, duration)]
        self.buf = bytearray()
        self.pending = None
        self.transport = None
        self.cseq = 0
        self.session = ""
        self.error = ""
        self.done = self.ready = False
        self.rtts = []
        self.dispatch_delays = []
        self.sent = 0
        self.stage = "connect"

    def connection_made(self, transport):
        self.transport = transport

    def fail(self, why):
        if not self.done and not self.error:
            self.error = f"{self.stage}: {why}"
        if self.pending and not self.pending.done():
            self.pending.set_exception(ConnectionError(str(why)))

    def connection_lost(self, exc):
        if not self.done:
            self.fail(exc or "unexpected EOF")

    def data_received(self, data):
        if self.done or self.error:
            return
        try:
            self.consume(data, clock() - self.window[0])
        except Exception as exc:
            self.fail(exc)
            if self.transport:
                self.transport.close()

    def consume(self, data, elapsed):
        b = self.buf
        b.extend(data)
        pos = 0
        while len(b) - pos >= 4:
            if b[pos] == 36:  # '$' + channel + network-order length
                ch, n = struct.unpack_from("!BH", b, pos + 1)
                end = pos + 4 + n
                if len(b) < end:
                    break
                check(6 <= ch <= 9, f"channel {ch}")
                track = self.tracks[(ch - 6)//2]
                if ch & 1:
                    check(n >= 4 and b[pos+4] >> 6 == 2, "bad RTCP framing")
                    if 0 <= elapsed < self.duration:
                        track.rtcp += 1
                else:
                    track.feed(b[pos+4:end], elapsed)
            else:
                sep = b.find(b"\r\n\r\n", pos)
                if sep < 0:
                    check(len(b)-pos < 65536, "RTSP header too large")
                    break
                lines = b[pos:sep].decode("ascii").split("\r\n")
                headers = {}
                for line in lines[1:]:
                    key, value = line.split(":", 1)
                    headers[key.lower()] = value.strip()
                size = int(headers.get("content-length", "0"))
                check(0 <= size <= 65536, "invalid Content-Length")
                end = sep + 4 + size
                if len(b) < end:
                    break
                check(lines[0].startswith("RTSP/1.0 200 "), lines[0])
                check(int(headers["cseq"]) == self.cseq, "wrong CSeq")
                check(self.pending is not None and not self.pending.done(), "unexpected reply")
                self.pending.set_result((headers, bytes(b[sep+4:end]), clock()))
            pos = end
        if pos:
            del b[:pos]

    async def request(self, method, path="", extra=""):
        self.stage = method + path
        check(not self.error, self.error)
        self.cseq += 1
        session = f"Session: {self.session}\r\n" if self.session else ""
        msg = f"{method} {URL}{path} RTSP/1.0\r\nCSeq: {self.cseq}\r\n{session}{extra}\r\n"
        self.pending = aio.get_running_loop().create_future()
        before = clock()
        self.transport.write(msg.encode("ascii"))
        h, body, after = await aio.wait_for(self.pending, 4)
        return h, body, (after-before)*1000

    async def run(self, count, barrier, origin):
        try:
            # Limit admission bursts to about 100 sessions a second across processes.
            await aio.sleep(max(0, origin + self.index/100 - clock()))
            loop = aio.get_running_loop()
            await aio.wait_for(loop.create_connection(lambda: self, HOST, PORT), 4)
            _, body, _ = await self.request("DESCRIBE", extra="Accept: application/sdp\r\n")
            check(b"H264/90000" in body and b"MPEG4-GENERIC/44100" in body, "wrong SDP")
            for t in (0, 1):
                pair = ("6-7", "8-9")[t]
                h, _, _ = await self.request("SETUP", f"/track{t}",
                    f"Transport: RTP/AVP/TCP;unicast;interleaved={pair}\r\n")
                sid = h["session"].split(";")[0]
                check(sid and (not t or sid == self.session), "session mismatch")
                check("interleaved="+pair in h["transport"], "channel mismatch")
                self.session = sid
            await self.request("PLAY")
            self.stage = "first media"
            limit = clock()+5
            while min(t.total for t in self.tracks) < 2:
                check(not self.error and clock()<limit, self.error or "missing dual RTP")
                await aio.sleep(.02)
            self.ready = True
            with barrier.get_lock():
                barrier.value += 1
            while self.window[0] == float("inf"):
                check(not self.error, self.error)
                await aio.sleep(.05)
            start = self.window[0]
            finish = start + self.duration
            due = start + OPTIONS_SPAN * self.index / count
            self.stage = "streaming"
            while due < finish:
                await aio.sleep(max(0, due-clock()))
                now = clock()
                self.dispatch_delays.append(1000 * max(0, now-due))
                check(now < finish, "receiver missed OPTIONS deadline")
                self.sent += 1
                _, _, ms = await self.request("OPTIONS")
                self.rtts.append(ms)
                due += 2
                self.stage = "streaming"
            await aio.sleep(max(0, finish-clock()) + 1 + self.index/count)
            await self.request("TEARDOWN")
        except Exception as exc:
            self.fail(str(exc) or type(exc).__name__)
        finally:
            self.done = True
            if self.transport:
                self.transport.close()

    def result(self):
        v, a = self.tracks
        lowest = min(sum(v.bins[i:i+10]) for i in range(self.duration-9))/10
        return dict(id=self.index, ready=self.ready, error=self.error, vfps=sum(v.bins)/self.duration,
                    afps=sum(a.bins)/self.duration, min10=lowest, max_video_gap_ms=v.pause_ms(),
                    seq_breaks=v.gaps+a.gaps, ts_breaks=v.bad_ts+a.bad_ts, rtp_bytes=v.nbytes+a.nbytes,
                    v_rtcp=v.rtcp, a_rtcp=a.rtcp, options_sent=self.sent, options_ok=len(self.rtts),
                    options_p99=pctl(self.rtts,.99), video_per_sec=v.bins, audio_per_sec=a.bins)


def split_groups(n, seed):
    # One probe per 20 consecutive IDs spreads admission times & OPTIONS phases.
    check(n >= 20 and n % 20 == 0, "levels must be multiples of 20")
    rng = random.Random(seed)
    probes = [i + rng.randrange(20) for i in range(0, n, 20)]
    selected = set(probes)
    rest = [i for i in range(n) if i not in selected]
    return [rest[i::4] for i in range(4)] + [probes]


async def heartbeat(window, duration, samples):
    # Independent of the OPTIONS timers. Skip missed ticks, never catch up in a burst.
    while window[0] == float("inf"):
        await aio.sleep(.02)
    end = window[0] + duration
    target = window[0] + .005
    while target < end:
        await aio.sleep(max(0, target-clock()))
        now = clock()
        samples.append(max(0, (now-target)*1000))
        target = now + .005


def stats(groups):
    rtts = [t for g in groups for t in g["rtts"]]
    delays = [t for g in groups for t in g["delays"]]
    ticks = [t for g in groups for t in g["ticks"]]
    count = sum(t >= 50 for t in rtts)
    return dict(clients=sum(len(g["rows"]) for g in groups), options=len(rtts),
                p50_ms=pctl(rtts,.50), p95_ms=pctl(rtts,.95), p99_ms=pctl(rtts,.99),
                ge50=count, ge50_pct=round(100*count/len(rtts),3) if rtts else None,
                dispatch_p99_ms=pctl(delays,.99), loop_lag_p99_ms=pctl(ticks,.99),
                loop_lag_max_ms=round(max(ticks),3) if ticks else None)


async def clients(ids, n, args, barrier, start, origin, out):
    window = [float("inf")]
    peers = [Peer(i, window, args.seconds) for i in ids]

    async def sync():
        while start.value == 0:
            await aio.sleep(.02)
        window[0] = start.value

    async def one(peer):
        await peer.run(n, barrier, origin)
        if not peer.ready:
            with barrier.get_lock():
                barrier.value += 1

    ticks = []
    await aio.gather(sync(), heartbeat(window,args.seconds,ticks), *(one(p) for p in peers))
    write_json(out, dict(ticks=ticks, rows=[p.result() for p in peers], rtts=[r for p in peers for r in p.rtts],
                         delays=[r for p in peers for r in p.dispatch_delays],
                         sessions=[p.session for p in peers if p.session]))


def worker(*args):
    aio.run(clients(*args))


def media(root, tmp, seconds):
    # Only reuse the project's existing ADTS test frames. No playback or re-encoding.
    raw = (root/"media/audio_test.aac").read_bytes()
    pos = frames = 0
    while pos < len(raw):
        h = raw[pos:pos+7]
        check(len(h)==7 and h[0]==255 and h[1]&0xf7==0xf1 and h[2]>>2==20 and h[6]&3==0,
              "need existing AAC-LC, 44100 Hz, ADTS, one block, no CRC")
        length = ((h[3]&3)<<11) | (h[4]<<3) | (h[5]>>5)
        check(7 < length <= 1403 and pos+length <= len(raw), "bad ADTS size")
        pos += length
        frames += 1
    check(frames, "empty AAC file")
    audio, video = tmp/"bench.aac", tmp/"bench.h264"
    with audio.open("wb") as f:
        for _ in range(math.ceil(seconds*AUDIO_RATE/frames)):
            f.write(raw)
    sp.run(["ffmpeg","-nostdin","-v","error","-f","lavfi","-i","testsrc2=size=640x360:rate=25",
            "-t",str(seconds),"-c:v","libx264","-threads","2","-preset","veryfast","-pix_fmt","yuv420p",
            "-g","25","-bf","0","-b:v","1945k","-minrate","1945k","-maxrate","1945k","-bufsize","3890k",
            "-x264-params","aud=1:repeat-headers=1:nal-hrd=cbr:scenecut=0","-f","h264",str(video)],check=True)
    with video.open("rb") as f:
        sps = re.search(b"\x00\x00\x01\x67(...)", f.read(65536), re.S)
        check(sps, "missing SPS")
        f.seek(0)
        digest = hashlib.sha256()
        for block in iter(lambda:f.read(1048576), b""):
            digest.update(block)
    return [str(video),sps[1].hex().upper(),str(audio)], dict(
        video_sha256=digest.hexdigest(), aac_input_sha256=hashlib.sha256(raw).hexdigest(),
        sps=sps[1].hex().upper(), source_seconds=seconds, video_mbps=video.stat().st_size*8/seconds/1e6,
        audio_mbps=len(raw)*8*AUDIO_RATE/frames/1e6)


def scratch_settings(header, connection, precise):
    """Pure function. Fail closed on an unrecognized source layout."""
    header, hcount = re.subn(rb"\bMAX_CONNECTIONS\s*=\s*\d+\s*;",
                              f"MAX_CONNECTIONS = {ADMISSION};".encode(), header)
    check(hcount==1,"unrecognized admission setting in RtspServer.h")
    rel = rb"started\s*=\s*sink->start\(\s*40\s*\)\s*;"
    ab = rb"started\s*=\s*sink->startPrecise\(\s*3600\s*,\s*90000\s*\)\s*;"
    nr, na = len(re.findall(rel,connection)), len(re.findall(ab,connection))
    check(nr+na==1, "unrecognized video start call; check RtspConnection.cpp")
    if precise:
        connection = re.sub(rel if nr else ab,b"started=sink->startPrecise(3600,90000);",connection)
    meta = dict(input_video_mode="relative" if nr else "absolute",
                built_video_mode="absolute" if precise or na else "relative",
                changed_video_in_scratch=bool(precise and nr))
    return header, connection, meta


def prepare_build(root, tmp, precise=True):
    tmp.mkdir(parents=True, exist_ok=False)
    src, builddir = tmp/"source", tmp/"build"
    src.mkdir()
    shutil.copytree(root/"src", src/"src")
    for name in ("main.cpp","CMakeLists.txt"):
        shutil.copyfile(root/name, src/name)
    header = src/"src/rtsp/RtspServer.h"
    connection = src/"src/rtsp/RtspConnection.cpp"
    h, c, settings = scratch_settings(header.read_bytes(),connection.read_bytes(),precise)
    header.write_bytes(h)
    connection.write_bytes(c)
    digest = hashlib.sha256()
    for f in sorted(src.rglob("*")):
        if f.is_file():
            digest.update(f.relative_to(src).as_posix().encode()+b"\0")
            digest.update(hashlib.sha256(f.read_bytes()).digest())
    settings["built_source_sha256"]=digest.hexdigest()
    return src, builddir, settings


# Independent diagnostic build: wrap the exact libc call sites used by this
# project. This is not a kernel-wide syscall tracer (no extra privileges).
DIAG_MAGIC = 0x4232444941473031
DIAG_NAMES = (
    "send_calls","send_success","send_bytes","send_short","send_eagain",
    "send_eintr","send_error","send_zero","epoll_ctl_calls","epoll_ctl_add",
    "epoll_ctl_mod","epoll_ctl_del","epoll_ctl_error","epoll_wait_calls",
    "epoll_wait_events",
)
DIAG_STRUCT = struct.Struct("="+"Q"*(len(DIAG_NAMES)+1))
DIAG_CPP = r"""
#include <cstdint>
#include <cstdlib>
#include <cerrno>
#include <sys/mman.h>
#include <sys/stat.h>
#include <sys/socket.h>
#include <sys/epoll.h>
#include <fcntl.h>
#include <unistd.h>

namespace {
constexpr uint64_t magic = 0x4232444941473031ULL;
enum Index {
    MAGIC, SEND, SEND_OK, SEND_BYTES, SEND_SHORT, SEND_EAGAIN,
    SEND_EINTR, SEND_ERROR, SEND_ZERO, CTL, CTL_ADD, CTL_MOD,
    CTL_DEL, CTL_ERROR, WAIT, WAIT_EVENTS, COUNT
};
uint64_t* counters = nullptr;
void add(Index i, uint64_t n=1) noexcept {
    if (counters) __atomic_fetch_add(&counters[i], n, __ATOMIC_RELAXED);
}
__attribute__((constructor)) void init() noexcept {
    const char* path=std::getenv("RTSP_B2_DIAG_FILE");
    if (!path) return;
    int fd=::open(path,O_RDWR|O_CLOEXEC);
    if(fd<0) return;
    struct stat st{};
    if (::fstat(fd,&st)!=0 || st.st_size!=sizeof(uint64_t)*COUNT) {
        ::close(fd);
        return;
    }
    void* p=::mmap(nullptr,sizeof(uint64_t)*COUNT,PROT_READ|PROT_WRITE,MAP_SHARED,fd,0);
    ::close(fd);
    if(p==MAP_FAILED) return;
    counters=static_cast<uint64_t*>(p);
    __atomic_store_n(&counters[MAGIC],magic,__ATOMIC_RELEASE);
}
}
extern "C" {
ssize_t __real_send(int,const void*,size_t,int);
int __real_epoll_ctl(int,int,int,struct epoll_event*);
int __real_epoll_wait(int,struct epoll_event*,int,int);
ssize_t __wrap_send(int fd,const void* data,size_t len,int flags) {
    ssize_t n=__real_send(fd,data,len,flags);
    int e=errno;
    add(SEND);
    if(n>0) {
        add(SEND_OK);
        add(SEND_BYTES,static_cast<uint64_t>(n));
        if(static_cast<size_t>(n)<len) add(SEND_SHORT);
    } else if(n==0) add(SEND_ZERO);
    else if(e==EAGAIN || e==EWOULDBLOCK) add(SEND_EAGAIN);
    else if(e==EINTR) add(SEND_EINTR);
    else add(SEND_ERROR);
    errno=e;
    return n;
}
int __wrap_epoll_ctl(int epfd,int op,int fd,struct epoll_event* ev) {
    int n=__real_epoll_ctl(epfd,op,fd,ev);
    int e=errno;
    add(CTL);
    if(op==EPOLL_CTL_ADD) add(CTL_ADD);
    else if(op==EPOLL_CTL_MOD) add(CTL_MOD);
    else if(op==EPOLL_CTL_DEL) add(CTL_DEL);
    if(n<0) add(CTL_ERROR);
    errno=e;
    return n;
}
int __wrap_epoll_wait(int epfd,struct epoll_event* ev,int maxevents,int timeout) {
    int n=__real_epoll_wait(epfd,ev,maxevents,timeout);
    int e=errno;
    add(WAIT);
    if(n>0) add(WAIT_EVENTS,static_cast<uint64_t>(n));
    errno=e;
    return n;
}
}
"""


def instrument_build(src):
    (src/"b2_diagnostic.cpp").write_text(DIAG_CPP,encoding="utf-8")
    with (src/"CMakeLists.txt").open("a",encoding="utf-8") as f:
        f.write("\n# Temporary benchmark instrumentation, not repository source.\n"
                "target_sources(rtsp_server PRIVATE b2_diagnostic.cpp)\n"
                "target_link_options(rtsp_server PRIVATE -Wl,--wrap=send "
                "-Wl,--wrap=epoll_ctl -Wl,--wrap=epoll_wait)\n")


def diag_snapshot(path):
    values = DIAG_STRUCT.unpack(path.read_bytes())
    check(values[0]==DIAG_MAGIC,"diagnostic wrapper not initialized; do not treat missing counts as zero")
    return {"diag_"+k:v for k,v in zip(DIAG_NAMES,values[1:])}


def diag_summary(first,last,seconds,rtp_bytes):
    span=last["t"]-first["t"]
    check(span>0,"invalid diagnostic interval")
    counts={k:last[k]-first[k] for k in ("diag_"+x for x in DIAG_NAMES)}
    check(all(v>=0 for v in counts.values()),"diagnostic counter regression")
    # Valid for this code path: all TCP data leaves via send(), with no sendmsg.
    check(counts["diag_send_calls"]>0 and counts["diag_epoll_wait_calls"]>0,
          "no send/epoll_wait calls observed; check linker wrapper coverage")
    for key in ("diag_send_calls","diag_epoll_ctl_calls","diag_epoll_ctl_mod","diag_epoll_wait_calls"):
        counts[key+"_per_sec"]=round(counts[key]/span,3)
        counts[key+"_per_gib"]=round(counts[key]*seconds/span/(rtp_bytes/2**30),3) if rtp_bytes else None
    ok=counts["diag_send_success"]
    counts["diag_mean_positive_send_bytes"]=round(counts["diag_send_bytes"]/ok,3) if ok else None
    # Samples are independent aligned counters; tiny read-boundary skew is possible.
    return counts



def compile_build(src, builddir):
    print("Isolated build:", src, flush=True)
    sp.run(["cmake","-S",str(src),"-B",str(builddir),"-DBUILD_TESTING=OFF",
            "-DCMAKE_BUILD_TYPE=Release","-DCMAKE_CXX_FLAGS_RELEASE=-O2 -DNDEBUG"],check=True)
    sp.run(["cmake","--build",str(builddir),"--target","rtsp_server","-j","2"],check=True)
    return builddir/"rtsp_server"


def cpu_ticks(stat):
    fields = stat.read_text().rsplit(")",1)[1].split()
    return int(fields[11])+int(fields[12])


def sample(pid, processes, diag_file=None):
    base = Path("/proc")/str(pid)
    rss = int((base/"statm").read_text().split()[1])*os.sysconf("SC_PAGE_SIZE")/1048576
    recv_ticks={f"worker_{i}":cpu_ticks(Path(f"/proc/{p.pid}/stat")) for i,p in enumerate(processes)}
    with open("/proc/stat") as f:
        ticks=[int(n) for n in f.readline().split()[1:9]]
    return dict(t=clock(), cpu=cpu_ticks(base/"stat"), main=cpu_ticks(base/f"task/{pid}/stat"),
                client=sum(recv_ticks.values()), guest_total=sum(ticks), guest_idle=sum(ticks[3:5]),
                rss_mib=round(rss,3), fds=len(os.listdir(base/"fd")), **recv_ticks,
                **(diag_snapshot(diag_file) if diag_file is not None else {}))


def csv_write(path, rows):
    with path.open("w",newline="",encoding="utf-8") as f:
        w=csv.DictWriter(f,fieldnames=list(rows[0]))
        w.writeheader()
        w.writerows(rows)


def summary(rows, rtts, n, seconds, sessions, before, after):
    checks = {
        "admission": len(rows)==n and all(r["ready"] for r in rows) and len(set(sessions))==n,
        "completion": all(not r["error"] for r in rows),
        "continuity": all(not (r["seq_breaks"] or r["ts_breaks"]) for r in rows),
        "video": all(r["vfps"]>=24.9 and r["min10"]>=24 for r in rows),
        "audio": all(abs(r["afps"]/AUDIO_RATE-1)<.01 for r in rows),
        "rtcp_seen": all(min(r["v_rtcp"],r["a_rtcp"])>0 for r in rows),
        "options": len(rtts)==n*(seconds//2) and all(r["options_ok"]==seconds//2 for r in rows),
        "latency": bool(rtts) and sorted(rtts)[max(0,math.ceil(len(rtts)*.99)-1)]<50,
        "fd_recovered": before==after
    }
    return dict(n=n, ready=sum(r["ready"] for r in rows), distinct_sessions=len(set(sessions)),
                completed=sum(not r["error"] for r in rows), seconds=seconds,
                v_min=round(min(r["vfps"] for r in rows),4), v_median=pctl([r["vfps"] for r in rows],.5),
                v_min10=min(r["min10"] for r in rows), a_min=round(min(r["afps"] for r in rows),4),
                max_video_gap_ms=max(r["max_video_gap_ms"] for r in rows),
                rtp_mbps=round(sum(r["rtp_bytes"] for r in rows)*8/seconds/1e6,3),
                seq_breaks=sum(r["seq_breaks"] for r in rows), ts_breaks=sum(r["ts_breaks"] for r in rows),
                options_ok=len(rtts), options_p50_ms=pctl(rtts,.50), options_p95_ms=pctl(rtts,.95),
                options_p99_ms=pctl(rtts,.99), options_ge40ms=sum(t>=40 for t in rtts),
                fd_before=before,fd_after=after,
                failed=[k for k,v in checks.items() if not v], short_pass=all(checks.values()))


def run_level(exe, inputs, n, args, dest, tmp):
    dest.mkdir()
    with socket.socket() as s:
        s.setsockopt(socket.SOL_SOCKET,socket.SO_REUSEADDR,1)
        s.bind((HOST,PORT))  # fail if occupied; never terminate another server
    jobs = []
    ctx = mp.get_context("spawn")
    barrier, start = ctx.Value("i",0), ctx.Value("d",0)
    with (dest/"server.log").open("wb") as log:
        diag_file=dest/"diagnostic-counters.bin" if args.diagnostic else None
        child_env=os.environ.copy()
        child_env.pop("RTSP_B2_DIAG_FILE",None)
        if diag_file is not None:
            diag_file.write_bytes(bytes(DIAG_STRUCT.size))
            child_env["RTSP_B2_DIAG_FILE"]=str(diag_file)
        server=sp.Popen([str(exe), *inputs],stdout=log,stderr=sp.STDOUT,env=child_env)
        try:
            base=Path(f"/proc/{server.pid}")
            deadline=clock()+5
            while True:
                check(server.poll() is None, "server exited, see server.log")
                inodes=set()
                for fd in (base/"fd").iterdir():
                    try:
                        inodes.add(os.readlink(fd))
                    except FileNotFoundError:
                        continue
                if any(len(parts)>9 and parts[1]=="0100007F:216A" and parts[3]=="0A"
                       and "socket:["+parts[9]+"]" in inodes
                       for parts in (s.split() for s in Path("/proc/net/tcp").read_text().splitlines())):
                    break
                check(clock()<deadline,"server did not bind 127.0.0.1:8554")
                time.sleep(.05)
            before=len(os.listdir(base/"fd"))
            groups=split_groups(n,args.seed)
            m=len(groups)
            origin=clock()+1
            files=[]
            for w in range(m):
                file=dest/f"worker-{w}-raw.json"
                p=ctx.Process(target=worker,args=(groups[w],n,args,barrier,start,origin,file))
                p.start()
                jobs.append(p)
                files.append(file)
            print(f"[{n}] server PID {server.pid}, 4 load workers + 1 probe worker, connecting...", flush=True)
            def alive():
                check(server.poll() is None,"server stopped unexpectedly")
                check(all(p.exitcode in (None,0) for p in jobs),"receiver process failed")
            while barrier.value<n:
                alive()
                check(clock()<origin+n/100+25, f"admission timeout {barrier.value}/{n}")
                time.sleep(.05)
            start.value=clock()+args.warm
            end=start.value+args.seconds
            print(f"[{n}] handshakes resolved, warm-up {args.warm}s, measuring {args.seconds}s",flush=True)
            time.sleep(max(0,start.value-clock()))
            samples=[sample(server.pid,jobs,diag_file)]
            while samples[-1]["t"]<end:
                alive()
                time.sleep(max(0,min(end,samples[-1]["t"]+.5)-clock()))
                samples.append(sample(server.pid,jobs,diag_file))
            # Keep process stats available until the final sample, then reap.
            for p in jobs:
                p.join(max(0,end+15-clock()))
                check(p.exitcode==0,"receiver timeout or failure")
            for _ in range(50):
                alive()
                after=len(os.listdir(base/"fd"))
                if after==before:
                    break
                time.sleep(.05)
            raw=[json.loads(f.read_text(encoding="utf-8")) for f in files]
            rows=sorted([r for g in raw for r in g["rows"]], key=lambda r:r["id"])
            res=summary(rows,[v for g in raw for v in g["rtts"]],n,args.seconds,
                        [v for g in raw for v in g["sessions"]],before,after)
            first,last=samples[0],samples[-1]
            for key in ("cpu","main","client"):
                res[key+"_pct"]=round(100*(last[key]-first[key])/os.sysconf("SC_CLK_TCK")/(last["t"]-first["t"]),2)
            delays=[d for g in raw for d in g["delays"]]
            res["client_dispatch_lag_p99_ms"]=pctl(delays,.99)
            res["client_dispatch_lag_max_ms"]=round(max(delays,default=0),3)
            res["worker_cpu_pct"]=[round(100*(last[k]-first[k])/os.sysconf("SC_CLK_TCK")/
                                          (last["t"]-first["t"]),2) for k in first if k.startswith("worker_")]
            total=last["guest_total"]-first["guest_total"]
            res["vm_nonidle_pct"]=round(100*(1-(last["guest_idle"]-first["guest_idle"])/total),2) if total else None
            res["rss_mib_peak"]=max(s["rss_mib"] for s in samples)
            res["fd_peak"]=max(s["fds"] for s in samples)
            res["clock_ticks_per_sec"]=os.sysconf("SC_CLK_TCK")
            res["load"]=stats(raw[:4])
            res["probe"]=stats(raw[4:])
            res["rtp_bytes"]=sum(r["rtp_bytes"] for r in rows)
            span = last["t"]-first["t"]
            res["cpu_sample_elapsed_s"]=round(span,6)
            for key in ("cpu","main","client"):
                cpu_s=(last[key]-first[key])/os.sysconf("SC_CLK_TCK")
                res[key+"_seconds"]=round(cpu_s,6)
                res[key+"_seconds_per_gib"]=round(cpu_s*args.seconds/span/(res["rtp_bytes"]/2**30),6) if res["rtp_bytes"] else None
            if diag_file is not None:
                res["diagnostic_counts"]=diag_summary(first,last,args.seconds,res["rtp_bytes"])
                res.update(res["diagnostic_counts"])
            res["seed"]=args.seed
            res["probe_is_last_worker"]=True
            res["options_ge50ms"]=sum(t>=50 for g in raw for t in g["rtts"])
            res["probe_valid"]=(res["probe"]["options"]==(n//20)*(args.seconds//2)
                               and res["load"]["options"]==(n-n//20)*(args.seconds//2)
                               and not set(res["failed"]).difference({"latency"}))
            per_worker=[]
            for i,g in enumerate(raw):
                per_worker.append(dict(worker=i,role="probe" if i==4 else "load",
                                       cpu=res["worker_cpu_pct"][i],**stats([g])))
            csv_write(dest/"workers.csv",per_worker)
            probe_ids=set(groups[-1])
            for row in rows:
                row["role"]="probe" if row["id"] in probe_ids else "load"
            for s in samples:
                s["t"]=round(s["t"]-start.value,4)
            csv_write(dest/"clients.csv",rows)
            csv_write(dest/"resources.csv",samples)
            write_json(dest/"summary.json",res)
            for r in [r for r in rows if r["error"]][:3]:
                print(f"Client {r['id']}: {r['error']}")
            print(json.dumps(res,ensure_ascii=False),flush=True)
            return res
        finally:
            for p in jobs:
                if p.is_alive():
                    p.terminate()
                p.join(3)
            if server.poll() is None:
                server.terminate()
                try:
                    server.wait(timeout=3)
                except sp.TimeoutExpired:
                    server.kill()
                    server.wait()


def self_test():
    """Wire-format fixtures only. These are not server benchmarks."""
    def wire(ch,payload):
        return struct.pack("!BBH",36,ch,len(payload))+payload

    def pkt(channel,seq,ts,marker=True):
        audio=channel==8
        return wire(channel,RTP.pack(128,(97 if audio else 96)+(128 if marker else 0),
                    seq%65536,ts%4294967296,123)+(b"\0\x10\0\x08x" if audio else b"\x65v"))

    def response(seq, body=b""):
        return (f"RTSP/1.0 200 OK\r\nCSeq: {seq}\r\nContent-Length: {len(body)}\r\n\r\n".encode()+body)

    p=Peer(0,[0],10)
    p.cseq=1
    from concurrent.futures import Future
    p.pending=Future()
    stream=(pkt(6,65535,-3600,False)+pkt(6,0,-3600)+response(1,b"SDP")+
            pkt(6,1,0)+pkt(8,4,-1024)+pkt(8,5,0)+wire(7,b"\x80\xc8\0\0"))
    for b in stream:
        p.consume(bytes([b]),.01)
    v,a=p.tracks
    check(p.pending.result()[1]==b"SDP" and not p.buf and v.rtcp==1, "fragmented RTSP/RTCP")
    check(v.total==2 and a.total==2 and not (a.gaps+v.gaps+a.bad_ts+v.bad_ts), "wrap/marker")
    p.consume(pkt(6,3,7200)+pkt(8,6,1024),1.5)
    check(v.gaps==1 and v.bad_ts==1 and a.total==3,"coalescing and gap detection")
    bad=Peer(0,[0],10)
    bad.data_received(b"RTSP/1.0 455 Method Not Valid in This State\r\nCSeq: 2\r\n\r\n")
    check("455" in bad.error,"455 reporting")
    malformed=Peer(0,[0],10)
    malformed.data_received(wire(6,b"short"))
    check("short RTP" in malformed.error,"truncation")
    healthy=Peer(0,[0],10)
    healthy.ready=True
    for k in range(250):
        healthy.consume(pkt(6,k*2,k*3600,False)+pkt(6,k*2+1,k*3600),k/25)
    for k in range(431):
        healthy.consume(pkt(8,k,k*1024),k/AUDIO_RATE)
    healthy.consume(wire(7,b"\x80\xc8\0\0")+wire(9,b"\x80\xc8\0\0"),3)
    healthy.rtts=[1.0]*5
    healthy.sent=5
    row=healthy.result()
    check(summary([row],healthy.rtts,1,10,["one"],10,10)["short_pass"],"healthy fixture")
    check(not summary([row,bad.result()],healthy.rtts,2,10,["one"],10,10)["short_pass"],"admission")
    check(not summary([row,row],healthy.rtts*2,2,10,["one","one"],10,10)["short_pass"],"unique sessions")
    check(not summary([row],[1,2,3,4,60],1,10,["one"],10,10)["short_pass"],"p99")
    check(not summary([row],healthy.rtts,1,10,["one"],10,11)["short_pass"],"fd leak")
    check(cpu_parse_test(),"proc parser")
    h=b"static constexpr size_t MAX_CONNECTIONS = 64;"
    rel=b"started = sink->start(40);"
    ab=b"started=sink->startPrecise(3600, 90000);"
    for src, setting, result in [(rel,True,"absolute"),(rel,False,"relative"),(ab,True,"absolute")]:
        h2,c2,meta=scratch_settings(h,src,setting)
        check(b"4096;" in h2 and meta["built_video_mode"]==result, "source settings")
        check((b"startPrecise" in c2)==(result=="absolute"),"video selection")
    for n in LEVELS:
        check(OPTIONS_SPAN*(n-1)/n < 1.901 and n < ADMISSION,"timing/admission")
    parts=split_groups(2000, 17)
    check([len(g) for g in parts]==[475]*4+[100], "worker sizes")
    check(sorted(i for g in parts for i in g)==list(range(2000)), "unique allocation")
    check([i//20 for i in parts[-1]]==list(range(100)), "probe distribution")
    mock=dict(rows=[{}], rtts=[1,49.99,50,65], delays=[1,2], ticks=[2,5])
    out=stats([mock,mock])
    check(out["ge50"]==4 and out["ge50_pct"]==50 and out["p99_ms"]==65 and
          out["loop_lag_p99_ms"]==5 and out["clients"]==2, "group aggregation")
    check(stats([])["p99_ms"] is None, "missing samples")
    print("A5 OFFLINE PASS | 4 x 475 + 100, spread across 100 strata, group percentiles and >=50 ms.")
    print("OFFLINE PASS | framing, interleaving, marker, wrap, loss, timestamps, 455, malformed, "
          "healthy/failed summaries, sessions, P99, FD, proc. No server capacity measured.")


def cpu_parse_test():
    fields=("S "+"0 "*10+"17 9 0 0").split()
    with tempfile.TemporaryDirectory() as d:
        f=Path(d)/"stat"
        f.write_text("55 (server test) "+" ".join(fields))
        return cpu_ticks(f)==26



# B2-specific version control, pairing, reproducibility and report generation.
BASELINE = "HEAD"
B2_FILES = {
    "src/network/TcpConnection.h", "src/network/TcpConnection.cpp",
    "src/rtp/RtpSink.h", "src/rtp/RtpSink.cpp",
    "src/media/MediaSession.h", "src/media/MediaSession.cpp",
    "src/rtp/RtpInstance.h", "src/rtp/RtpInstance.cpp",
    "src/rtsp/RtspConnection.h", "src/rtsp/RtspConnection.cpp",
}
METRICS = (
    "cpu_pct", "main_pct", "cpu_seconds_per_gib", "main_seconds_per_gib",
    "client_pct", "vm_nonidle_pct", "rtp_mbps", "v_min", "v_min10", "a_min",
    "max_video_gap_ms", "options_p50_ms", "options_p95_ms", "options_p99_ms",
    "options_ge50_pct", "load.p99_ms", "probe.p99_ms", "load.loop_lag_p99_ms",
    "probe.loop_lag_p99_ms", "client_dispatch_lag_p99_ms", "rss_mib_peak",
    "fd_peak", "fd_before", "fd_after", "seq_breaks", "ts_breaks",
    *("diag_"+x for x in DIAG_NAMES),
    "diag_send_calls_per_sec","diag_send_calls_per_gib","diag_epoll_ctl_calls_per_sec",
    "diag_epoll_ctl_calls_per_gib","diag_epoll_ctl_mod_per_sec","diag_epoll_ctl_mod_per_gib",
    "diag_epoll_wait_calls_per_sec","diag_epoll_wait_calls_per_gib","diag_mean_positive_send_bytes",
)


def git(root, *cmd, required=True):
    proc = sp.run(["git", "-C", str(root), *cmd], capture_output=True, text=True)
    if proc.returncode:
        if required:
            raise ValueError(f"git {' '.join(cmd)}: {proc.stderr.strip()}")
        return "unknown"
    return proc.stdout.strip()


def snapshot_ref(root, ref, dst):
    # Export only tracked build inputs; never checkout/reset/stash local changes.
    commit = git(root, "rev-parse", "--verify", ref+"^{commit}")
    data = sp.check_output(["git", "-C", str(root), "archive", "--format=tar",
                            commit, "src", "main.cpp", "CMakeLists.txt"])
    dst.mkdir()
    with tarfile.open(fileobj=io.BytesIO(data)) as archive:
        for member in archive.getmembers():
            path = Path(member.name)
            check(not path.is_absolute() and ".." not in path.parts
                  and (member.isfile() or member.isdir()), "unsafe git archive member")
            archive.extract(member, dst)
    return {"git_head": commit, "source": "git archive", "ref": ref}


def describe_tree(root):
    return dict(source=str(root), git_head=git(root, "rev-parse", "HEAD", required=False),
                source_changes=git(root, "status", "--porcelain", "--",
                                   "src","main.cpp","CMakeLists.txt", required=False))


def manifest(src):
    return {f.relative_to(src).as_posix(): hashlib.sha256(f.read_bytes()).hexdigest()
            for f in sorted(src.rglob("*")) if f.is_file()}


def audit(before, after, allow_extra):
    a,b = manifest(before),manifest(after)
    changed = sorted(k for k in a.keys() | b.keys() if a.get(k)!=b.get(k))
    extra = sorted(set(changed)-B2_FILES)
    check(changed, "identical normalized source trees; if B2 is committed, specify --before-ref B1_COMMIT")
    check("src/network/TcpConnection.cpp" in changed and
          "src/media/MediaSession.cpp" in changed and
          "src/rtsp/RtspConnection.cpp" in changed,
          "expected B2 TcpConnection/MediaSession/RTSP changes missing; verify baseline and candidate")
    def present(root, file, token):
        return token in (root/file).read_text(encoding="utf-8", errors="replace")
    for src in (before,after):
        check(present(src,"src/network/Buffer.cpp","appendTwo") and
              present(src,"src/rtsp/RtspConnection.cpp","cbSendRtpInterleaved"),
              "both versions must already contain the taught B1 optimization (appendTwo/cbSendRtpInterleaved)")
    check(not present(before,"src/network/TcpConnection.cpp","tryFlushMedia") and
          not present(before,"src/media/MediaSession.cpp","handleFrameDone"),
          "baseline already contains B2; specify actual B1 ref or directory")
    check(present(after,"src/network/TcpConnection.cpp","tryFlushMedia") and
          present(after,"src/media/MediaSession.cpp","handleFrameDone") and
          present(after,"src/rtp/RtpSink.cpp","mFrameDoneCallback"),
          "candidate missing taught B2 frame-flush markers; verify source layout")
    check(allow_extra or not extra,
          "non-B2 source differences: "+", ".join(extra)+
          ". Use actual B1 baseline or --allow-extra-diff (confounded comparison).")
    return dict(changed_files=changed, extra_files=extra,
                before_sha256=a, after_sha256=b, only_expected_paths=not extra)


def get_metric(row,key):
    for part in key.split("."):
        row = row.get(part) if isinstance(row,dict) else None
    return row if isinstance(row,(float,int)) and math.isfinite(row) else None


def delta_pct(before,after):
    return round((after-before)/before*100,4) if before else None


def paired_rows(results):
    groups={}
    for row in results:
        groups.setdefault((row["n"],row["pair"]),{})[row["variant"]]=row
    pairs=[]
    for (n,pair),group in sorted(groups.items()):
        if set(group)!={"before","after"}:
            continue
        a,b = group["before"],group["after"]
        valid = bool(a["probe_valid"] and b["probe_valid"])
        for key in METRICS:
            x,y=get_metric(a,key),get_metric(b,key)
            pairs.append(dict(n=n,pair=pair,order=a["pair_order"],valid_media_pair=valid,
                              metric=key,before=x,after=y,
                              delta=round(y-x,6) if x is not None and y is not None else None,
                              delta_pct=delta_pct(x,y) if x is not None and y is not None else None,
                              before_failed=";".join(a["failed"]),after_failed=";".join(b["failed"])))
    return pairs


def report(results,out):
    write_json(out/"summary.json",results)
    rows=paired_rows(results)
    if not rows:
        return
    csv_write(out/"paired_runs.csv",rows)
    agg=[]
    for n in sorted({r["n"] for r in rows}):
        for key in METRICS:
            group=[r for r in rows if r["n"]==n and r["metric"]==key]
            if key.startswith("diag_") and not results[0].get("diagnostic"):
                continue
            valid=[r for r in group if r["valid_media_pair"] and r["delta"] is not None]
            def median(k):
                values=[r[k] for r in valid if r[k] is not None]
                return round(statistics.median(values),6) if values else None
            agg.append(dict(n=n,metric=key,total_pairs=len(group),valid_pairs=len(valid),
                            before_median=median("before"),after_median=median("after"),
                            paired_delta_median=median("delta"),paired_delta_pct_median=median("delta_pct")))
    csv_write(out/"comparison.csv",agg)
    write_json(out/"comparison.json",agg)
    show=("cpu_pct","main_pct","cpu_seconds_per_gib","rtp_mbps","options_p99_ms",
          "load.p99_ms","probe.p99_ms","rss_mib_peak","options_ge50_pct",
          "diag_epoll_ctl_calls","diag_epoll_ctl_mod","diag_epoll_ctl_calls_per_gib",
          "diag_send_calls","diag_send_calls_per_gib","diag_mean_positive_send_bytes",
          "diag_send_eagain","diag_send_short","diag_epoll_wait_calls")
    lines=["# B2 paired benchmark (B1 vs B1+B2)", "",
           "Mode: "+("INSTRUMENTED diagnostic; CPU/latency not comparable to clean runs." if results[0].get("diagnostic") else "CLEAN performance."),
           "Delta = after - before; negative CPU/latency delta is better.",
           "Only media-valid pairs enter medians; latency failures are retained.",
           "P99 is end-to-end. Loopback results are not physical-network capacity.",
           "", "| Sessions | Metric | B1 median | B1+B2 median | Paired median delta % | Valid pairs |",
           "|---:|---|---:|---:|---:|---:|"]
    for r in agg:
        if r["metric"] in show:
            def fmt(x): return "-" if x is None else f"{x:.4f}"
            lines.append(f'| {r["n"]} | {r["metric"]} | {fmt(r["before_median"])} | '
                         f'{fmt(r["after_median"])} | {fmt(r["paired_delta_pct_median"])} | '
                         f'{r["valid_pairs"]}/{r["total_pairs"]} |')
    (out/"report.md").write_text("\n".join(lines)+"\n",encoding="utf-8")


def b2_self_test():
    self_test()
    for n in (100,1000,1500,2000):
        groups=split_groups(n,17)
        check(len(groups[-1])==n//20 and sorted(sum(groups,[]))==list(range(n)), "scaled allocation")
    a=dict(n=2000,pair=1,pair_order="AB",variant="before",probe_valid=True,
           failed=["latency"],cpu_pct=70,cpu_seconds_per_gib=1.4)
    b=dict(a,variant="after",cpu_pct=63,cpu_seconds_per_gib=1.26,failed=[])
    rows=paired_rows([a,b])
    row=next(r for r in rows if r["metric"]=="cpu_pct")
    check(row["delta"]==-7 and row["delta_pct"]==-10 and row["valid_media_pair"],"pair delta")
    with tempfile.TemporaryDirectory() as tmp:
        root=Path(tmp)
        report([a,b],root)
        check((root/"report.md").is_file() and (root/"comparison.csv").is_file(),"report output")
        bad=dict(b,probe_valid=False,failed=["continuity"])
        report([a,bad],root)
        r=next(r for r in json.loads((root/"comparison.json").read_text()) if r["metric"]=="cpu_pct")
        check(r["valid_pairs"]==0 and r["before_median"] is None,"invalid pair exclusion")
        x,y=root/"x",root/"y"
        for path in B2_FILES | {"src/network/Buffer.cpp"}:
            for base,txt in ((x,"old"),(y,"new")):
                f=base/path; f.parent.mkdir(parents=True,exist_ok=True)
                if path=="src/network/Buffer.cpp":
                    txt="appendTwo"
                elif path=="src/rtsp/RtspConnection.cpp":
                    txt+=" cbSendRtpInterleaved"
                elif base==y and path=="src/network/TcpConnection.cpp":
                    txt+=" tryFlushMedia"
                elif base==y and path=="src/media/MediaSession.cpp":
                    txt+=" handleFrameDone"
                elif base==y and path=="src/rtp/RtpSink.cpp":
                    txt+=" mFrameDoneCallback"
                f.write_text(txt)
        check(len(audit(x,y,False)["changed_files"])==10,"source audit")
    with tempfile.TemporaryDirectory() as tmp:
        f=Path(tmp)/"counters.bin"
        f.write_bytes(DIAG_STRUCT.pack(DIAG_MAGIC,*([10]*len(DIAG_NAMES))))
        first=dict(t=1,**diag_snapshot(f))
        f.write_bytes(DIAG_STRUCT.pack(DIAG_MAGIC,*([20]*len(DIAG_NAMES))))
        last=dict(t=11,**diag_snapshot(f))
        r=diag_summary(first,last,10,2**30)
        check(r["diag_send_calls"]==10 and r["diag_send_calls_per_gib"]==10
              and r["diag_mean_positive_send_bytes"]==1,"diagnostic diff")
    print("B2 OFFLINE PASS | scaled clients, pairing, signed delta, invalid-pair exclusion, reports, source audit, diagnostic counter parser.")


def main():
    p=argparse.ArgumentParser(description="B2 paired TCP RTP loopback benchmark (B1 vs B1+B2). No repository changes.")
    p.add_argument("--self-test",action="store_true")
    source=p.add_mutually_exclusive_group()
    source.add_argument("--before-ref",default=BASELINE,help="B1 git commit/ref (default HEAD, only if B2 uncommitted)")
    source.add_argument("--before-dir",type=Path,help="independent B1 source tree")
    p.add_argument("--after-dir",type=Path,default=Path.cwd(),help="B1+B2 working tree (default cwd)")
    p.add_argument("--allow-extra-diff",action="store_true",help="allow non-B2 paths; comparison is confounded")
    p.add_argument("--levels",default="2000",help="comma-separated multiples of 20 (20..4000), default 2000")
    p.add_argument("--repeats",type=int,default=3,help="number of A/B pairs per level, default 3")
    p.add_argument("--seed",type=int,default=17)
    p.add_argument("--seconds",type=int,default=60)
    p.add_argument("--warm",type=int,default=10)
    p.add_argument("--cooldown",type=float,default=3)
    p.add_argument("--out",type=Path,default=None)
    p.add_argument("--diagnostic",action="store_true",help="instrumented build, separate syscall-count comparison")
    p.add_argument("--precise",action="store_true",help="compatibility flag; absolute schedule is always used")
    args=p.parse_args()
    if args.self_test:
        b2_self_test()
        return 0
    check(sys.platform.startswith("linux"),"run in Ubuntu/Linux")
    import resource
    levels=[int(v.strip()) for v in args.levels.split(",")]
    check(levels and len(set(levels))==len(levels) and all(20<=n<=4000 and n%20==0 for n in levels),
          "levels must be distinct multiples of 20 in [20,4000]")
    check(10<=args.seconds<=120 and args.seconds%2==0 and 2<=args.warm<=15
          and 1<=args.repeats<=20 and 0<=args.cooldown<=120,"invalid duration/repeats/cooldown")
    after=args.after_dir.expanduser().resolve()
    for f in ("src/rtsp/RtspServer.h","media/audio_test.aac","main.cpp","CMakeLists.txt"):
        check((after/f).is_file(),f"missing candidate {f}")
    for tool in ("cmake","c++","ffmpeg","git"):
        check(shutil.which(tool),f"missing {tool}")
    soft,hard=resource.getrlimit(resource.RLIMIT_NOFILE)
    needed=max(levels)+64
    check(hard<0 or hard>=needed,f"FD hard limit {hard} below {needed}")
    if 0<=soft<needed:
        resource.setrlimit(resource.RLIMIT_NOFILE,(needed,hard))
        soft=needed
    with socket.socket() as probe:
        probe.setsockopt(socket.SOL_SOCKET,socket.SO_REUSEADDR,1)
        probe.bind((HOST,PORT))
    out=(args.out or Path.home()/("rtsp-b2-diagnostic-results" if args.diagnostic else "rtsp-b2-results")).expanduser().resolve()/f"{time.strftime('%Y%m%d-%H%M%S')}-{os.getpid()}"
    out.mkdir(parents=True,exist_ok=False)
    print("RESULTS:",out,flush=True)
    env=dict(version=VERSION,diagnostic=args.diagnostic,version_labels={"before":"B1","after":"B1+B2"},platform=platform.platform(),python=sys.version,vcpus=os.cpu_count(),
             levels=levels,repeats=args.repeats,seconds=args.seconds,warm=args.warm,
             seed=args.seed,cooldown=args.cooldown,soft_fd=soft,hard_fd=hard,
             admission_limit=ADMISSION,server_flags="-O2 -DNDEBUG",video_schedule="absolute 3600/90000",
             workers=5,load_workers=4,probe_fraction=.05,transport="loopback TCP channels 6-7/8-9",
             options_period_s=2,options_phase_span_s=OPTIONS_SPAN,rr=False,
             ffmpeg=sp.check_output(["ffmpeg","-version"],text=True).splitlines()[0],
             compiler=sp.check_output(["c++","--version"],text=True).splitlines()[0])
    results=[]
    try:
        with tempfile.TemporaryDirectory(prefix="rtsp-b2-") as folder:
            tmp=Path(folder)
            if args.before_dir:
                before=args.before_dir.expanduser().resolve()
                before_info=describe_tree(before)
            else:
                before=tmp/"baseline"
                before_info=snapshot_ref(after,args.before_ref,before)
            env["before"]=before_info
            env["after"]=describe_tree(after)
            a_src,a_build,a_settings=prepare_build(before,tmp/"before-build")
            b_src,b_build,b_settings=prepare_build(after,tmp/"after-build")
            env["before"].update(a_settings)
            env["after"].update(b_settings)
            env["audit"]=audit(a_src,b_src,args.allow_extra_diff)
            write_json(out/"environment.json",env)
            print("Changed files:",", ".join(env["audit"]["changed_files"]),flush=True)
            if env["audit"]["extra_files"]:
                print("WARNING: non-B2 source changes; no isolated attribution.",flush=True)
            if args.diagnostic:
                for source in (a_src,b_src):
                    instrument_build(source)
                env["diagnostic_wrapper_sha256"]=hashlib.sha256(DIAG_CPP.encode()).hexdigest()
                env["instrumented_source_sha256"]={
                    "before":manifest(a_src),"after":manifest(b_src)}
                env["diagnostic_scope"]="linker-wrapped send/epoll_ctl/epoll_wait calls; sampled during steady window"
                write_json(out/"environment.json",env)
            exe={"before":compile_build(a_src,a_build),"after":compile_build(b_src,b_build)}
            # Exactly one encoding; both versions consume the same frozen files.
            # Allow 40 seconds admission plus additional slack at 4000 sessions.
            inputs,meta=media(after,tmp,args.seconds+args.warm+max(levels)//100+55)
            env.update(meta)
            env["audio_sha256"]=hashlib.sha256(Path(inputs[2]).read_bytes()).hexdigest()
            env["binary_sha256"]={k:hashlib.sha256(v.read_bytes()).hexdigest() for k,v in exe.items()}
            env["groups"]={str(n):split_groups(n,args.seed) for n in levels}
            write_json(out/"environment.json",env)
            for n in levels:
                for pair in range(1,args.repeats+1):
                    order=("before","after") if pair%2 else ("after","before")
                    label="AB" if pair%2 else "BA"
                    for variant in order:
                        variant_dir=out/f"{n}-pair{pair:02d}-{variant}"
                        print(f"\n[{n}] pair {pair}/{args.repeats} {label} {variant}",flush=True)
                        row=run_level(exe[variant],inputs,n,args,variant_dir,tmp)
                        row.update(variant=variant,pair=pair,pair_order=label,
                                   version_label="B1" if variant=="before" else "B1+B2", diagnostic=args.diagnostic,
                                   options_ge50_pct=round(100*row["options_ge50ms"]/row["options_ok"],5)
                                   if row["options_ok"] else None)
                        write_json(variant_dir/"summary.json",row)
                        results.append(row)
                        report(results,out)
                        time.sleep(args.cooldown)
            print((out/"report.md").read_text(encoding="utf-8"))
            print("RESULTS:",out)
            print("All scheduled pairs complete. Check comparison.csv and individual failed lists.")
            # Baseline latency failures are not a reason to discard an otherwise-valid pair.
            return 0 if all(r["probe_valid"] for r in results) and all(
                r["short_pass"] for r in results if r["variant"]=="after") else 1
    except (Exception,KeyboardInterrupt) as exc:
        write_json(out/"error.json",dict(error=str(exc) or type(exc).__name__,completed_runs=len(results)))
        report(results,out)
        raise


if __name__=="__main__":
    try:
        sys.exit(main())
    except (OSError,ValueError,sp.CalledProcessError,KeyboardInterrupt) as exc:
        print("B2 ERROR:",exc,file=sys.stderr)
        sys.exit(2)
