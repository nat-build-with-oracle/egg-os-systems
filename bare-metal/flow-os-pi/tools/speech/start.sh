#!/usr/bin/env bash
# Speech to text for the Raspberry Pi with the orb, in one line: this starts the engines and the server in front of them. Ctrl-C ends all.
#
#   start.sh gpu=MODEL --lan                        a speech model on this computer's Intel GPU. --lan: the Pi can reach it
#   start.sh gpu=MODEL mac=ME@MY-MAC:50065 --lan    and a speech server that already runs on a Mac, at its port 50065: through ssh
#
# NAME=MODEL             a file as the Pi has it on its card. The model runs in a box (docker) without a network, which gets built once
# NAME=cpu:MODEL         the same on the processor, to compare. It needs no GPU
# NAME=USER@HOST:PORT    a tunnel with your ssh key. Nothing is started or changed on that computer
# Everything else goes to server.py as it is. "server.py --help" explains what that can be, and what happens to the sound.
set -euo pipefail
here=$(cd "$(dirname "$0")" && pwd)
if [ $# = 0 ] || [ "$1" = -h ] || [ "$1" = --help ]; then sed -n '2,/^[^#]/s/^# \{0,1\}//p' "$0"; exit; fi

box=${SPEECH_BOX:-rpi-flow-speech}                             # the image, and the first part of each container's name
image=$box:$(sha256sum "$here/gpu/Dockerfile" | cut -c1-12)    # from another Dockerfile comes another box
card=${SPEECH_GPU:-/dev/dri/renderD128}                        # if there are several GPUs
memory=${SPEECH_MEMORY:-1000m}                                 # for each model
cache=${XDG_CACHE_HOME:-$HOME/.cache}/rpi-flow-speech          # the model's programs for the GPU, compiled: they take a minute
run=$(mktemp -d "${XDG_RUNTIME_DIR:-/tmp}/rpi-flow-speech.XXXXXX")   # the sockets. Nobody else gets into this folder
children=()
end() {
  trap '' INT TERM HUP
  [ ${#children[@]} = 0 ] || kill "${children[@]}" 2> /dev/null || true
  [ ${#children[@]} = 0 ] || wait "${children[@]}" || true
  rm -r "$run"
}
trap end EXIT
trap 'exit 130' INT HUP
trap 'exit 0' TERM                                            # as systemd wants it

keep() {        # NAME WHEN COMMAND...   again, if it ends. WHEN: "always", or "ready": only if it has worked before
  local name=$1 when=$2 code; shift 2
  trap '' INT HUP                                              # Ctrl-C reaches everybody here. "end" ends us, and we end the command
  trap 'kill "$!" 2> /dev/null; wait "$!"; exit' TERM          # and do not wait for all: the sed behind our output ends only after us
  while :; do
    code=0
    "$@" < /dev/null & wait "$!" || code=$?
    [ $code != 137 ] || echo "$name: Linux ended it, because it needs more than $memory of memory. An i8 file needs less;" \
      "SPEECH_MEMORY=1500m allows more" >&2
    [ "$when" = always ] || [ -S "$run/$name.sock" ] || exit 1
    echo "$name: it has ended. Again in 5 seconds" >&2
    sleep 5 & wait "$!"
  done
}

model() {       # NAME DEVICE FILE
  [ -f "$3" ] || { echo "$1: there is no file \"$3\". What it can be: start.sh --help" >&2; exit 1; }
  local gpu=() file; file=$(realpath "$3")
  if [ "$2" = GPU ]; then
    [ -c "$card" ] || { echo "$1: there is no $card: Linux knows no GPU here" >&2; exit 1; }
    gpu=(--device "$card" --group-add "$(stat -c %g "$card")")
  fi
  for i in {1..10}; do                                         # docker needs a moment to clear away the box of the last time
    [ -n "$(docker ps -aq --filter "name=^$box-$1$")" ] || break
    [ "$i" -lt 10 ] || { echo "$1: it runs already. This ends it: docker stop $box-$1" >&2; exit 1; }
    sleep 1
  done
  if ! docker image inspect "$image" > /dev/null 2>&1; then
    echo "$1: the box gets built, only this once"
    docker build -q -t "$image" "$here/gpu" > /dev/null
  fi
  mkdir -p "$cache"
  # shellcheck disable=SC2086
  keep "$1" ready docker run --rm --init --name "$box-$1" --network none --read-only --tmpfs /tmp:size=50m \
    --memory "$memory" --memory-swap "$memory" --cpus 3 --pids-limit 200 --cap-drop ALL --security-opt no-new-privileges \
    --user "$(id -u):$(id -g)" "${gpu[@]}" ${SPEECH_DOCKER:-} -e NEO_CACHE_PERSISTENT=1 -e NEO_CACHE_DIR=/cache \
    -v "$cache:/cache" -v "$here:/speech:ro" -v "$file:/model.ears:ro" -v "$run:/run/speech" "$image" \
    python3 -I /speech/gpu/engine.py /model.ears "/run/speech/$1.sock" --on "$2" > >(sed -u "s/^/$1: /") 2>&1 &
}

tunnel() {      # NAME USER@HOST PORT
  keep "$1" always ssh -N -o BatchMode=yes -o ExitOnForwardFailure=yes -o ConnectTimeout=10 -o ServerAliveInterval=10 \
    -o ServerAliveCountMax=3 -o StreamLocalBindUnlink=yes -o StreamLocalBindMask=0177 -L "$run/$1.sock:127.0.0.1:$3" "$2" &
}

for_server=() wait_for=()
for given; do
  name=${given%%=*} value=${given#*=}
  if ! [[ $given =~ ^[A-Za-z0-9_.-]+= ]] || [[ $value =~ ^(unix|https?): ]]; then
    for_server+=("$given")
    continue
  fi
  case $value in
    cpu:*) model "$name" CPU "${value#cpu:}"; wait_for+=("$name:300") ;;
    *@*:[0-9]*) tunnel "$name" "${value%:*}" "${value##*:}"; wait_for+=("$name:10") ;;
    *) model "$name" GPU "$value"; wait_for+=("$name:300") ;;
  esac
  children+=("$!")
  for_server+=("$name=unix:$run/$name.sock")
done

[ ${#children[@]} = 0 ] || echo "The engines get ready. That takes up to two minutes the first time"
for i in "${!wait_for[@]}"; do
  name=${wait_for[i]%:*} patience=${wait_for[i]#*:}
  until [ -S "$run/$name.sock" ] || [ "$patience" = 0 ]; do
    kill -0 "${children[i]}" 2> /dev/null || exit 1            # it has said why
    sleep 1
    patience=$((patience - 1))
  done
done
echo
python3 -B "$here/server.py" "${for_server[@]}" &
children+=("$!")
wait "$!"                                                      # not in the foreground: bash would not hear a signal before it has ended
