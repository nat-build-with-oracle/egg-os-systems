#!/usr/bin/env bash
# The voices for "bridge.py --voice edge" and "--voice vachana", in one folder: ./tools/voices.sh [FOLDER]. Needs uv. 64 MB of model, 0.4 GB of packages
set -euo pipefail
to=${1:-$HOME/.local/share/claw-voices}
from=https://huggingface.co/VIZINTZOR/VachanaTTS/resolve/6fa5f03a26f8ec0c0e0582e9e6812efa84d38688
mkdir -p "$to/model"
[ -x "$to/env/bin/python" ] || uv venv -q --python 3.12 "$to/env"
uv pip install -q --python "$to/env/bin/python" vachanatts==0.0.7 'edge-tts>=7.4.3' miniaudio==1.61
for f in voices/th_f_1.onnx speaker_config.json; do
  [ -s "$to/model/${f##*/}" ] || { curl -fsSL -o "$to/model/${f##*/}.new" "$from/$f"; mv "$to/model/${f##*/}.new" "$to/model/${f##*/}"; }
done
"$to/env/bin/python" -I - "$to/model/th_f_1.onnx" <<'P'
import hashlib, sys
got = hashlib.sha256(open(sys.argv[1], "rb").read()).hexdigest()
sys.exit(0 if got == "e87f6d6f825680118cc412f6f9da944bdece5ebe772769a14b2d8359a07c5bf1" else f"th_f_1.onnx is another file: {got}")
P
echo "ready: $to"
