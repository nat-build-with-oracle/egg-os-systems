#!/usr/bin/env bash
# In the room: plays the computer to look at. sshd on 10.0.5.2:22 with the line that README.md gives, and a herdr with the session "pi" and another one.   black.sh KEY.pub
set -euo pipefail
export HOME=/tmp/black LANG=C.UTF-8 SHELL=/bin/bash TERM=xterm-256color; mkdir -p $HOME/.ssh /run/sshd; chmod 700 $HOME/.ssh
ssh-keygen -q -t ed25519 -N '' -f /tmp/host_key
printf 'restrict,from="10.0.5.15",command="PI_LOOK_HERDR=/work/in/herdr-linux-x86_64 HOME=/tmp/black /lab/tools/pi-look --agents" %s claw-linux\n' "$(cat "$1")" > $HOME/.ssh/authorized_keys
printf 'Port 22\nListenAddress 10.0.5.2\nHostKey /tmp/host_key\nAuthorizedKeysFile /tmp/black/.ssh/authorized_keys\nPermitRootLogin forced-commands-only\nPasswordAuthentication no\nUsePAM no\nStrictModes no\nPidFile none\nLogLevel VERBOSE\n' > /tmp/sshd_config
/usr/sbin/sshd -f /tmp/sshd_config -E /tmp/sshd.log
h=/work/in/herdr-linux-x86_64
for s in pi secret; do
  setsid $h --session $s server > /tmp/herdr-$s.log 2>&1 < /dev/null &
  for _ in {1..100}; do $h --session $s pane list > /dev/null 2>&1 && break; sleep .1; done
  $h --session $s workspace create --label $s > /dev/null
  $h --session $s pane rename w1:p1 "$s-pane" > /dev/null
done
$h --session pi pane run w1:p1 'PS1="black:$ "; clear; echo "สวัสดีจาก black ที่นี่มีน้ำ"; date' > /dev/null
$h --session secret pane run w1:p1 'echo NOBODY-SEES-THIS' > /dev/null
setsid $h server > /tmp/herdr.log 2>&1 < /dev/null &
for _ in {1..100}; do $h pane list > /dev/null 2>&1 && break; sleep .1; done
$h workspace create --cwd /tmp/room-of-an-agent > /dev/null 2>&1 || $h workspace create --cwd /tmp > /dev/null
$h pane run w1:p1 'echo ALSO-NOT-THIS' > /dev/null
$h pane report-agent w1:p1 --source test --agent claude --state working > /dev/null 2>&1 || true
cut -d' ' -f1,2 /tmp/host_key.pub
