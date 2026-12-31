#!/usr/bin/env bash
# In the tool box: ../build test
set -euo pipefail
at=$(mktemp -d); trap 'rm -r "$at"' EXIT
gcc -std=gnu11 -O2 -Wall -Wextra -Wno-unused-function -fsanitize=address,undefined -fno-sanitize-recover -I /lab/src -I /flow/src/core -o "$at/shrink" /lab/test/shrink.c /lab/src/shrink.c -lm
mkdir -p "$at/a/voice-pi" "$at/a/flow-os-pi"
cp -r /lab/tools /lab/test "$at/a/voice-pi"; mkdir -p "$at/a/flow-os-pi/tools" "$at/a/flow-os-pi/test"; cp -r /flow/tools/speech "$at/a/flow-os-pi/tools"; cp /flow/test/hat.py "$at/a/flow-os-pi/test"
python3 -B "$at/a/voice-pi/test/test.py" "$at/shrink"
