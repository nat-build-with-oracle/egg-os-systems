#!/usr/bin/env bash
# In the tool box: builds the test of src/pi/listen.cpp and runs it three times, each time with another model or cutter
#   listen.sh CIRCLE_TREE OUT_FOLDER thread|address,undefined PHRASES
set -euo pipefail
circle=$1 phrases=$4 here=$(cd "$(dirname "$0")" && pwd)
flags="-g1 -O1 -fsanitize=$3 -fno-sanitize-recover=undefined"
mkdir -p "$2" && cd "$2"
clang -std=gnu11 $flags -w -c "$here/model.c"
# At each branch of ears.c a core may have to wait. And ears_kind: see listen.cpp
clang -std=gnu11 $flags -Wall -Wextra -fsanitize-coverage=trace-pc -Dears_kind=real_kind -c "$here/../../src/core/ears.c"
printf '%s\n' ears-file ears-math ears-mel ears-words ears-tidy text phrase speech | xargs -P 4 -I{} clang -std=gnu11 $flags -Wall -Wextra -c "$here/../../src/core/{}.c"
clang++ -std=c++17 -fno-exceptions -fno-rtti $flags -Wall -Wextra -Wno-format-zero-length -DRASPPI=3 -DAARCH=64 \
  -I"$circle/include" -idirafter "$circle/addon" -o listen "$here/listen.cpp" ./*.o -lm -lpthread

run() {         # LOG PROGRAM...: the thread sanitizer cannot start at each place where the kernel may put a program: then once more
  local result=1
  for _ in $(seq 200); do
    result=0; timeout 100 "${@:2}" > "$1" 2>&1 || result=$?
    grep -q "CHECK failed: tsan_platform" "$1" || break
  done 2> /dev/null
  return $result
}
runs=(); result=0
run words ./listen "$phrases" 1 0 0 & runs+=($!)
run steps ./listen "$phrases" 2 1 0 & runs+=($!)
run phrases ./listen "$phrases" 3 0 1 & runs+=($!)
for r in "${runs[@]}"; do wait "$r" || result=$?; done
cat words steps phrases
exit $result
