#!/usr/bin/env bash
# In the tool box: our terminal for this computer, and what it makes of the text on standard input, as PNG
set -euo pipefail
mkdir -p /tmp/f && cp /usr/share/fonts/truetype/{jetbrains-mono/JetBrainsMono-Regular,jetbrains-mono/JetBrainsMono-Bold,tlwg/TlwgMono,dejavu/DejaVuSansMono}.ttf /tmp/f/
gcc -std=gnu17 -O2 -Wall -Wextra -DFONT_FOLDER='"/tmp/f/"' -I/work/get -o /tmp/term /lab/src/term.c -lvterm -lutil -lm
/tmp/term --picture "${W:-1280}" "${H:-720}" "192.0.2.15 | door: there | look: there" > /tmp/p.ppm
python3 -Ic 'from PIL import Image; import sys; Image.open("/tmp/p.ppm").save(sys.stdout.buffer, "PNG")'
