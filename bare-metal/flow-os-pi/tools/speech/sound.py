"""What the server and its engines both need: a phrase as it comes over HTTP, in the form that OpenAI made common, and the WAV file in it.

Everything here gets bytes from strangers. It takes a phrase of 16000 samples a second, 16 bits, one channel, or raises Wrong with a
sentence that a person can use. Python's own library only."""
import array, math, operator, re, struct

RATE = 16000                                                   # samples a second, 2 bytes each
QUIET = 32768 * 10 ** (-46 / 20)                               # a phrase is at least so loud on average. 32768 is the loudest that there is


class Wrong(ValueError):
    """What is wrong with a request, for the one who sent it"""


def form(kind, body):
    """The fields of multipart/form-data: {name: bytes}. kind: the Content-Type, which says what stands between them"""
    edge = re.search(r'boundary=(?:"([^"\r\n]{1,70})"|([^\s;,"]{1,70}))', kind, re.I)
    if not kind.lower().startswith("multipart/form-data") or not edge:
        raise Wrong("send multipart/form-data with the fields file and model")
    edge = b"\r\n--" + (edge[1] or edge[2]).encode("latin-1")
    body = b"\r\n" + body                                      # so that the first edge looks like the others
    fields, at = {}, body.find(edge)
    while at >= 0:
        start = at + len(edge)
        if body[start:start + 2] == b"--":                     # the last one
            return fields
        at = body.find(edge, start)
        head, there, value = body[start:at].partition(b"\r\n\r\n")
        name = re.search(rb'\bname="([^"\r\n]*)"', head)
        if not there or not name or len(fields) == 20:
            break
        fields.setdefault(name[1].decode("utf-8", "replace"), value)
    raise Wrong("the form in the request is broken")


def samples(wav):
    """The samples of a WAV file, as bytes. What its head says about lengths is not believed: only what is there counts"""
    if wav[:4] != b"RIFF" or wav[8:12] != b"WAVE":
        raise Wrong("the file is no WAV file")
    at, how = 12, None
    while at + 8 <= len(wav):
        name, size = struct.unpack_from("<4sI", wav, at)
        at += 8
        if name == b"fmt " and size >= 16 and at + 16 <= len(wav):
            how = struct.unpack_from("<HHIIHH", wav, at)
        if name == b"data":
            if not how:
                break
            code, channels, rate, _, _, bits = how
            if (channels, rate, bits) != (1, RATE, 16) or code not in (1, 0xfffe):
                raise Wrong(f"the sound must have {RATE} samples a second, 16 bits and one channel, not {rate}, {bits} and {channels}")
            sound = wav[at:at + size]
            return sound[:len(sound) // 2 * 2]
        at += size + size % 2
    raise Wrong("the WAV file has no sound in it")


def lift(sound):
    """A quiet phrase gets as loud as QUIET, as on the Pi itself. Without this a microphone that is much too quiet leaves nothing for the
    model to write down, see tools/ears/RESULTS.md. A loud one stays as it is, and nothing gets cut off at the top"""
    x = array.array("h", sound)                                # the byte order is that of WAV, as on every computer that this is made for
    n = len(x) or 1
    loud = math.sqrt(max(sum(map(operator.mul, x, x)) / n - (sum(x) / n) ** 2, 0))
    if loud < 1 or loud >= QUIET:                              # silence, or loud enough
        return sound
    gain = QUIET / loud
    try:
        return array.array("h", map(round, map(gain.__mul__, x))).tobytes()
    except OverflowError:                                      # a click in silence: only as loud as it can get
        gain = 32767 / max(max(x), -min(x))
        return array.array("h", map(round, map(gain.__mul__, x))).tobytes()


def wav(sound):
    """The other way: samples with a new head"""
    return struct.pack("<4sI4s4sIHHIIHH4sI", b"RIFF", len(sound) + 36, b"WAVE",
                       b"fmt ", 16, 1, 1, RATE, RATE * 2, 2, 16, b"data", len(sound)) + sound
