# RTSP Server

基于 Linux C++17 从零实现的轻量级 RTSP 流媒体服务器，采用 Reactor 事件驱动架构，支持 H.264/AAC 音视频传输、RTP over UDP/TCP、RTCP 反馈及多客户端共享媒体分发。

## 1. 技术栈

- C++17、Linux、CMake
- Socket、epoll LT、Reactor
- ThreadPool、Mutex、Condition Variable
- timerfd、eventfd
- RTSP、SDP、RTP、RTCP
- H.264、AAC、Annex B、ADTS
- FFmpeg、Python 自动化测试

## 2. 核心功能

- 支持 OPTIONS、DESCRIBE、SETUP、PLAY、TEARDOWN。
- 支持 H.264/AAC 音视频双轨道传输。
- 支持 H.264 Single NAL Unit、FU-A 分片及 AAC AU Header 封包。
- 支持 RTP over UDP 和 TCP Interleaved。
- 支持 RTCP SR、RR、SDES、RTT 计算及反馈校验。
- 支持多客户端共享媒体源与独立传输会话。
- 基于线程池实现有界异步媒体预读，通过 eventfd 通知 Reactor 恢复媒体消费。
- 支持非阻塞 TCP 收发、发送背压、连接限额及超时回收。

## 3. 项目结构

```text
rtsp_server/
├── src/
│   ├── common/       # 公共运行环境
│   ├── scheduler/    # Reactor、I/O及定时事件
│   ├── network/      # Socket、Buffer、TCP连接
│   ├── thread/       # 线程及线程池
│   ├── media/        # 媒体源、媒体会话
│   ├── rtp/          # RTP、RTCP及媒体Sink
│   └── rtsp/         # RTSP协议及服务器
├── media/            # 测试媒体
├── tests/            # 单元测试、集成测试
├── main.cpp
└── CMakeLists.txt
```

## 4. 编译

```bash
git clone https://github.com/unilafdnm/rtsp_server.git
cd rtsp_server

cmake -S . -B build
cmake --build build -j$(nproc)
```

## 5. 运行

服务器支持 H.264 裸流及可选的 AAC ADTS 裸流。

```bash
./build/rtsp_server video.h264 <profile_level_id> audio.aac
```

profile_level_id 需要与实际 H.264 SPS 参数一致。当前视频媒体源采用固定 25 fps。

默认播放地址：

```text
rtsp://127.0.0.1:8554/test
```

使用 ffplay 播放：

```bash
ffplay -rtsp_transport tcp rtsp://127.0.0.1:8554/test
```

```bash
ffplay -rtsp_transport udp rtsp://127.0.0.1:8554/test
```

## 6. 自动化测试

```bash
ctest --test-dir build --output-on-failure

timeout 45s python3 -u tests/test_rtcp.py
```

RTCP 集成测试需要 FFmpeg、Python 3，并要求 8554 端口未被占用。

最新本地测试结果：

- CTest：4/4 PASS，总耗时 7.94 秒。
- RTCP 集成测试：7/7 PASS。
- 已验证双轨传输、独立 Session、RTCP 反馈、异步预读及断连资源回收等场景。

## 7. 项目边界

本项目主要面向 Linux 网络编程及音视频协议学习。采用共享媒体源、固定视频帧率及受控媒体格式，不以完整商用流媒体服务器为目标。生产级压力测试、极端异常回滚及完整优雅退出尚未全面验收。

## 8. 参考项目

[BXC_RtspServer_study — Study5](https://gitee.com/beixiaocai/BXC_RtspServer_study)

参考其基本模块设计，独立实现并完善 RTSP/RTP/RTCP、事件调度及异步媒体处理等核心链路。