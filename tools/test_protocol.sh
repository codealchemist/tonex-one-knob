#!/bin/sh
# Builds and runs the host tests (protocol, session, simulator). Needs only
# the system C++ compiler.
set -e
cd "$(dirname "$0")/.."
mkdir -p .pio/host-test
c++ -std=c++17 -O1 -g -Wall -Wextra -Werror -fsanitize=address,undefined \
  -Isrc \
  tools/test_protocol.cpp src/tonex/protocol.cpp src/tonex/params.cpp \
  src/tonex/mock_device.cpp src/tonex/session.cpp \
  -o .pio/host-test/test_protocol
.pio/host-test/test_protocol
