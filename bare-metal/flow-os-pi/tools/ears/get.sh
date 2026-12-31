#!/usr/bin/env bash
# Fetches a speech model, and makes sure that it is the very file that was tried here. Or texts for the language file.
#   get.sh openthai|edge|pathumma|texts [FOLDER]        the folder is .work/models or .work/texts if none is given
set -euo pipefail
me=$(realpath "$0")
cd "$(dirname "$me")/../.."
what=${1:-} to=${2:-}

fetch() {        # URL FILE [CURL'S OPTIONS]
  [ -e "$2" ] && return
  curl -fL --retry 3 "${@:3}" -o "$2.part" "$1"
  mv "$2.part" "$2"
}
model() {        # REPOSITORY COMMIT FILE SHA256 LICENCE
  mkdir -p "${to:=.work/models}"
  fetch "https://huggingface.co/$1/resolve/$2/$3" "$to/$3"
  echo "$4  $to/$3" | sha256sum -c
  echo "$5"
}

case $what in
  openthai)      # its licence wants to go wherever the model goes
    at=3791e157165e9f72d1c7010858de5228203be860
    model iapp/OpenThai2.1-ASR-Edge-20261205 $at \
      OpenThai2.1-ASR-Edge-20261205.nemo 1d7ca4a77be756ae40b9ca7c81341ea366ab3dc6fbbbabf8cf6a166447480a93 \
      "OpenThai2.1 ASR Edge by iApp Technology: OpenThai Community License 1.1. Free for yourself, for research, and for whoever earns up to
10 million dollars a year. If you pass it on, also as ears.bin on a card: together with its LICENSE and NOTICE, which now lie beside it."
    for text in LICENSE NOTICE; do
      fetch "https://huggingface.co/iapp/OpenThai2.1-ASR-Edge-20261205/resolve/$at/$text" "$to/OpenThai2.1-ASR-Edge.$text"
    done ;;
  edge) model typhoon-ai/typhoon-asr-edge 292f9ef53c50c5ca7c07970dd8d7a56dc05b4e80 \
      typhoon_asr_edge.nemo 5a66e44bf6467c91ca01898cd166c7c57dc1482f5da66026fc87102fd78aa3b9 \
      "Typhoon ASR Edge by SCB 10X: CC-BY-SA-4.0. If you pass it on, also as ears.bin: name them, and under the same licence." ;;
  pathumma) model nectec/Pathumma-stt-th-fastconformer-rnnt-large c9074ec12890932fe8bfe2e0380b52612201a596 \
      pathumma-stt-th-fastconformer-rnnt-large.nemo da2a54dd50e7a4cb6c7482737094f15282ae70db65c844708bae774204bb01a8 \
      "Pathumma STT by NECTEC: CC-BY-4.0. If you pass it on, also as ears.bin: name them, and say that the numbers were rounded." ;;
  texts)         # 900 MB. They change with time, so there is no checksum
    mkdir -p "${to:=.work/texts}"
    fetch https://dumps.wikimedia.org/thwiki/latest/thwiki-latest-pages-articles.xml.bz2 "$to/wikipedia.xml.bz2"
    fetch https://data.statmt.org/cc-100/th.txt.xz "$to/web.xz" -r 0-259999999            # CC-100: only its first 260 MB
    fetch https://object.pouta.csc.fi/OPUS-OpenSubtitles/v2018/mono/th.txt.gz "$to/subtitles.gz"
    tools/ears/plain-text.py "$to/wikipedia.xml.bz2" "$to/wikipedia.txt"
    tools/ears/plain-text.py "$to/web.xz" "$to/web.txt" --most 600
    tools/ears/plain-text.py "$to/subtitles.gz" "$to/subtitles.txt" --least 12 --most 400
    echo "Wikipedia: CC-BY-SA-4.0. CC-100: web pages, under the terms of Common Crawl. The subtitles are from http://www.opensubtitles.org/,
and whoever collected them asks for this link in what is made with them." ;;
  *) sed -n '2,/^set/p' "$me" | sed '$d; s/^# \?//'; exit 2 ;;
esac
