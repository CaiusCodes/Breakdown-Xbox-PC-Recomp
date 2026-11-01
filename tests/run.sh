#!/bin/sh
# host unit tests for platform-neutral runtime code (Linux/macOS, any C++20 compiler)
set -e
cd "$(dirname "$0")/.."
c++ -std=c++20 -O1 -Isdk/runtime tests/frame_stats_test.cpp sdk/runtime/core/frame_stats.cpp -o /tmp/frame_stats_test -lpthread
/tmp/frame_stats_test
