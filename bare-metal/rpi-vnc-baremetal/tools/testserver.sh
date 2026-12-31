#!/usr/bin/env bash
# The remote computer: a real VNC server (TigerVNC) whose screen is a test picture with a number, or with the time.
#   testserver.sh start N [WxH] [Xvnc options] | picture N | clock SECONDS-FROM-UTC | desktop SECONDS-FROM-UTC | stop
set -euo pipefail
export DISPLAY=:0
draw() {
  /usr/bin/python3 -I /lab/tools/testcard.py "$1" "$(cat /tmp/size)" /pi/sent.png
  hsetroot -full /pi/sent.png > /dev/null
}
end() {   # of the clock and the desktop, except this process
  for old in $(pgrep -x openbox; pgrep -f 'testserver.sh clock|desktop.py'); do [ "$old" = $$ ] || kill "$old" 2> /dev/null || true; done
}
stop() {  # whatever answers at 10.0.2.2:5900
  pkill -x Xtigervnc || true
  pkill -CONT -x Xtigervnc || true                             # a frozen one ends only when it goes on
  pkill -f 'relay.py|accountserver.py|largeserver.py|sizeserver.py|hostileserver.py' || true
  for _ in $(seq 50); do pgrep -x Xtigervnc > /dev/null || break; sleep 0.1; done
}
case $1 in
  stop) stop ;;
  picture) end; draw "$2" ;;
  clock)
    end
    while pgrep -x Xtigervnc > /dev/null; do
      now=$(date +%s)
      draw "$(date -u -d "@$((now + $2))" +%T)"
      while [ "$(date +%s)" = "$now" ]; do sleep 0.05; done
    done ;;
  desktop)                                                     # windows to move, to type in and to draw in
    end
    export LANG=C.UTF-8
    hsetroot -solid '#31415e' > /dev/null
    openbox > /tmp/openbox.log 2>&1 &
    exec /usr/bin/python3 -I /lab/tools/desktop.py "$2" ;;
  start)
    stop
    n=$2 size=${3:-1280x720}; shift 2; shift || true
    echo "$size" > /tmp/size
    Xtigervnc :0 -geometry "$size" -depth 24 -rfbport 5900 -interface 10.0.2.2 -AlwaysShared -SecurityTypes None -desktop "Test picture" \
      "$@" > /pi/server.log 2>&1 &
    for _ in $(seq 50); do xset q > /dev/null 2>&1 && break; sleep 0.1; done
    draw "$n" ;;
esac
