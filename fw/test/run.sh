#!/bin/sh
# SPDX-License-Identifier: Apache-2.0
# The debug port's commands against a simulated target, on this computer
set -e
cd "$(dirname "$0")"
mkdir -p ../build-test
${CC:-cc} -std=gnu11 -g -Wall -Wextra -fsanitize=address,undefined -DPROBE_HOST_TEST=1 -o ../build-test/test_dap test_dap.c sim.c ../src/dap.c
../build-test/test_dap
