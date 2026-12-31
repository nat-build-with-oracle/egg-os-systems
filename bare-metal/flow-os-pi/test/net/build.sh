#!/usr/bin/env bash
# In the tool box: build.sh CIRCLE_TREE OUT. Circle's network code for this computer, under the sanitizers. MORE=-finstrument-functions: net.cpp says what for
set -euo pipefail
circle=$1 out=$2 here=$(cd "$(dirname "$0")" && pwd)
mkdir -p "$out"; cd "$out"
sed 's/asm volatile ("mrs %0, fpcr" : "=r" (nFPCR));/nFPCR = 0;/' "$circle/lib/sched/task.cpp" > task.cpp
flags="${MORE:-} -g -O1 -fsanitize=address,undefined -fno-sanitize=alignment,vptr,function -fno-sanitize-recover=undefined -fno-omit-frame-pointer -DAARCH=64 -DRASPPI=3 -DSTDLIB_SUPPORT=1 -DMAX_TASKS=64 -DMAINPROC=circle_main -DNO_CALIBRATE_DELAY -D__circle__=510101 -DDEPTH=32"
cxx="clang++ -std=c++17 -fno-exceptions -fno-rtti -fno-builtin -w $flags -I$here -I$circle/include"
srcs="task.cpp $here/net.cpp"
for f in arphandler checksumcalculator dhcpclient dnsclient httpdaemon icmphandler igmphandler ipaddress linklayer netbuffer netbufferqueue netconfig netconnection netdevlayer \
  netqueue netsocket netsubsystem nettask networklayer phytask reassemblyqueue retranstimeoutcalc routecache socket tcpconnection tcprejector transportlayer udpconnection
do srcs="$srcs $circle/lib/net/$f.cpp"; done
for f in netdevice macaddress string ptrlist ptrarray sched/scheduler sched/synchronizationevent; do srcs="$srcs $circle/lib/$f.cpp"; done
for s in $srcs; do echo "$s"; done | xargs -P 6 -I{} sh -c "$cxx"' -c -o $(basename {} .cpp).o {}'
clang -g -O1 -fsanitize=address -Wall -c -o fiber.o "$here/fiber.c"
clang++ -fsanitize=address,undefined -o net *.o
