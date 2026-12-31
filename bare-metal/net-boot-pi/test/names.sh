#!/usr/bin/env bash
# In the tool box: does ../tools/names.py find what it is for? Small programs with and without the mistake, compiled and linked as ours are
set -euo pipefail
at=$(mktemp -d -p /work names.XXXXXX); trap 'rm -r "$at"' EXIT; cd "$at"
arm=$(echo /opt/arm/bin/*-elf-g++); arm=${arm%g++}
make() { "${arm}g++" -c -g -O2 -ffunction-sections -fdata-sections -ffreestanding -fno-exceptions -fno-rtti "$1.cpp" -o "$2"; }
try() {                                                        # WANT WHAT: a.cpp and b.cpp become a program, with a library of two parts
  make a a.o; make b b.o; rm -f kernel8.map
  "${arm}ld" --gc-sections -e start -Map kernel8.map -o kernel8.elf a.o b.o "$at/libs.a"
  local out rc=0; out=$(python3 -IB /lab/tools/names.py "$at" /work) || rc=$?
  [ "$rc" = "$1" ] && { [ "$rc" = 0 ] || grep -q "TWO OF ONE NAME: .*$3" <<< "$out"; } || { echo "BAD  names.py ends with $rc: $2"; echo "$out"; exit 1; }
  echo "ok   $2"
}
mkdir lib
echo 'struct Task { virtual void Run(); }; void Task::Run() {} extern "C" int one() { return 1; }' > c.cpp; make c lib/c.o
echo 'extern "C" int two() { return 2; }' > d.cpp; make d lib/d.o
"${arm}ar" rc libs.a lib/c.o lib/d.o
echo 'struct Task { virtual void Run(); }; extern "C" int one(), two(); void go(Task *);' > base.h
echo '#include "base.h"
struct Door : Task { int n = 1; void Run() override { n += one(); } };' > door.h
main='void b(); void go(Task *t) { t->Run(); } extern "C" void start() { Door d; go(&d); b(); }'
printf '#include "door.h"\n%s\n' "$main" > a.cpp
printf '#include "door.h"\nvoid b() { Door d; go(&d); }\n' > b.cpp
try 0 "one class from one header, in two files, is fine"
printf '#include "base.h"\nstruct Door : Task { int n = 1; void Run() override { n -= two(); } }; void b() { Door d; go(&d); }\n' > b.cpp
try 1 "two classes named Door, and the linker says nothing: found" Door
cp b.cpp two.cpp; sed -i 's/^struct Door/namespace { &/; s/; void b()/; } void b()/' b.cpp; grep -q '^namespace { struct Door.*}; } void b()' b.cpp
try 0 "the remedy, one of them in a namespace without a name, is fine"
cp two.cpp b.cpp; sed -i 's/Door/Gate/g' b.cpp
try 0 "Door and Gate are fine"
echo 'extern "C" int two() { return 3; }' >> b.cpp
try 1 "a function of ours with a name of the library: found" two
