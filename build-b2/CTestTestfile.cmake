# CMake generated Testfile for 
# Source directory: /home/wang/rtsp_server
# Build directory: /home/wang/rtsp_server/build-b2
# 
# This file includes the relevant testing commands required for 
# testing this directory and lists subdirectories to be tested as well.
add_test(prefetch "/home/wang/rtsp_server/build-b2/test_prefetch")
set_tests_properties(prefetch PROPERTIES  TIMEOUT "10" _BACKTRACE_TRIPLES "/home/wang/rtsp_server/CMakeLists.txt;101;add_test;/home/wang/rtsp_server/CMakeLists.txt;0;")
add_test(async_media "/home/wang/rtsp_server/build-b2/test_async_media")
set_tests_properties(async_media PROPERTIES  TIMEOUT "20" _BACKTRACE_TRIPLES "/home/wang/rtsp_server/CMakeLists.txt;117;add_test;/home/wang/rtsp_server/CMakeLists.txt;0;")
add_test(threadpool "/home/wang/rtsp_server/build-b2/test_threadpool")
set_tests_properties(threadpool PROPERTIES  TIMEOUT "10" _BACKTRACE_TRIPLES "/home/wang/rtsp_server/CMakeLists.txt;136;add_test;/home/wang/rtsp_server/CMakeLists.txt;0;")
add_test(media "/usr/bin/python3" "/home/wang/rtsp_server/tests/test_media.py")
set_tests_properties(media PROPERTIES  TIMEOUT "15" WORKING_DIRECTORY "/home/wang/rtsp_server/build-b2" _BACKTRACE_TRIPLES "/home/wang/rtsp_server/CMakeLists.txt;145;add_test;/home/wang/rtsp_server/CMakeLists.txt;0;")
