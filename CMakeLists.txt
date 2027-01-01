cmake_minimum_required(VERSION 3.16)
project(rtsp_server LANGUAGES CXX)

#C++ 编译标准
set(CMAKE_CXX_STANDARD 17)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_CXX_EXTENSIONS OFF)

# 线程库
set(THREADS_PREFER_PTHREAD_FLAG ON)
find_package(Threads REQUIRED)

#核心静态库

add_library(rtsp_core STATIC
    # 事件调度模块
    ${CMAKE_CURRENT_SOURCE_DIR}/src/scheduler/io_event.cpp
    ${CMAKE_CURRENT_SOURCE_DIR}/src/scheduler/TriggerEvent.cpp
    ${CMAKE_CURRENT_SOURCE_DIR}/src/scheduler/TimerEvent.cpp
    ${CMAKE_CURRENT_SOURCE_DIR}/src/scheduler/Timer.cpp
    ${CMAKE_CURRENT_SOURCE_DIR}/src/scheduler/TimerManager.cpp
    ${CMAKE_CURRENT_SOURCE_DIR}/src/scheduler/Poller.cpp
    ${CMAKE_CURRENT_SOURCE_DIR}/src/scheduler/EpollPoller.cpp
    ${CMAKE_CURRENT_SOURCE_DIR}/src/scheduler/EventScheduler.cpp

    # 网络模块
    ${CMAKE_CURRENT_SOURCE_DIR}/src/network/Buffer.cpp
    ${CMAKE_CURRENT_SOURCE_DIR}/src/network/SendQueue.cpp
    ${CMAKE_CURRENT_SOURCE_DIR}/src/network/SocketsOps.cpp
    ${CMAKE_CURRENT_SOURCE_DIR}/src/network/InetAddress.cpp
    ${CMAKE_CURRENT_SOURCE_DIR}/src/network/TcpConnection.cpp

    # 线程模块
    ${CMAKE_CURRENT_SOURCE_DIR}/src/thread/Thread.cpp
    ${CMAKE_CURRENT_SOURCE_DIR}/src/thread/ThreadPool.cpp
    ${CMAKE_CURRENT_SOURCE_DIR}/src/thread/EventLoopThread.cpp
    ${CMAKE_CURRENT_SOURCE_DIR}/src/thread/EventLoopThreadPool.cpp

    # 公共环境
    ${CMAKE_CURRENT_SOURCE_DIR}/src/common/UsageEnvironment.cpp

    # 媒体模块
    ${CMAKE_CURRENT_SOURCE_DIR}/src/media/MediaSource.cpp
    ${CMAKE_CURRENT_SOURCE_DIR}/src/media/H264FileMediaSource.cpp
    ${CMAKE_CURRENT_SOURCE_DIR}/src/media/MediaSession.cpp
    ${CMAKE_CURRENT_SOURCE_DIR}/src/media/MediaSessionManager.cpp
    ${CMAKE_CURRENT_SOURCE_DIR}/src/media/AACFileMediaSource.cpp

    # RTP 模块
    ${CMAKE_CURRENT_SOURCE_DIR}/src/rtp/Rtp.cpp
    ${CMAKE_CURRENT_SOURCE_DIR}/src/rtp/RtpInstance.cpp
    ${CMAKE_CURRENT_SOURCE_DIR}/src/rtp/RtpSink.cpp
    ${CMAKE_CURRENT_SOURCE_DIR}/src/rtp/H264FileSink.cpp
    ${CMAKE_CURRENT_SOURCE_DIR}/src/rtp/AACFileSink.cpp
    ${CMAKE_CURRENT_SOURCE_DIR}/src/rtp/Rtcp.cpp
    ${CMAKE_CURRENT_SOURCE_DIR}/src/rtp/RtcpInstance.cpp

    # RTSP 模块
    ${CMAKE_CURRENT_SOURCE_DIR}/src/rtsp/RtspConnection.cpp
    ${CMAKE_CURRENT_SOURCE_DIR}/src/rtsp/RtspServer.cpp
    ${CMAKE_CURRENT_SOURCE_DIR}/src/rtsp/RtspConnectionManager.cpp

)

target_include_directories(rtsp_core PUBLIC
    ${CMAKE_CURRENT_SOURCE_DIR}/src/common
    ${CMAKE_CURRENT_SOURCE_DIR}/src/media
    ${CMAKE_CURRENT_SOURCE_DIR}/src/network
    ${CMAKE_CURRENT_SOURCE_DIR}/src/rtp
    ${CMAKE_CURRENT_SOURCE_DIR}/src/rtsp
    ${CMAKE_CURRENT_SOURCE_DIR}/src/scheduler
    ${CMAKE_CURRENT_SOURCE_DIR}/src/thread
)

target_link_libraries(rtsp_core PUBLIC
    Threads::Threads
)

target_compile_options(rtsp_core PRIVATE
    -Wall
    -Wextra
)

# RTSP 服务器
add_executable(rtsp_server main.cpp)

target_link_libraries(rtsp_server PRIVATE
    rtsp_core
)

# 测试模块
include(CTest)

if(BUILD_TESTING)

    add_executable(test_prefetch
        tests/test_prefetch.cpp
    )

    target_link_libraries(test_prefetch
        PRIVATE rtsp_core
    )

    add_test(NAME prefetch
        COMMAND test_prefetch
    )

    set_tests_properties(prefetch
        PROPERTIES TIMEOUT 10
    )

    add_executable(test_async_media
        tests/test_async_media.cpp
    )

    target_link_libraries(test_async_media
        PRIVATE rtsp_core
    )

    add_test(NAME async_media
        COMMAND test_async_media
    )

    set_tests_properties(async_media
        PROPERTIES TIMEOUT 20
    )

    add_executable(test_aac tests/test_aac.cpp)
    target_link_libraries(test_aac PRIVATE rtsp_core)

    add_executable(test_threadpool tests/test_threadpool.cpp)
    target_link_libraries(test_threadpool PRIVATE rtsp_core)

    add_executable(test_media tests/test_media.cpp)
    target_link_libraries(test_media PRIVATE rtsp_core)

    # add_test(NAME epoll COMMAND test_epoll)
    # add_test(NAME scheduler COMMAND test_scheduler)
    add_test(NAME threadpool COMMAND test_threadpool)

    find_package(Python3 REQUIRED COMPONENTS Interpreter)

    configure_file(
        ${CMAKE_CURRENT_SOURCE_DIR}/media/media_test.h264
        ${CMAKE_CURRENT_BINARY_DIR}/media_test.h264
        COPYONLY
    )
    add_test(
        NAME media
        COMMAND ${Python3_EXECUTABLE}
                ${CMAKE_CURRENT_SOURCE_DIR}/tests/test_media.py
    )

    set_tests_properties(media PROPERTIES
        WORKING_DIRECTORY ${CMAKE_CURRENT_BINARY_DIR}
        TIMEOUT 15
    )

    set_tests_properties(threadpool
        PROPERTIES TIMEOUT 10
    )

endif()