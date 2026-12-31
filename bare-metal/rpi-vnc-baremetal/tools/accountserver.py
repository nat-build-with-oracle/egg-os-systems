"""accountserver.py USER PASSWORD: the test computer behind the login of a Mac (security type 30, Apple's account login). It logs the Pi in
itself, and then hands it to TigerVNC. The decryption is OpenSSL's, so our own encryption is checked by somebody else's."""
import hashlib, secrets, socket, struct, subprocess, sys, threading

# The 1024 bits that RFC 2409 calls the second Oakley group; a Mac sends 1024 bits, too
PRIME = int("FFFFFFFFFFFFFFFFC90FDAA22168C234C4C6628B80DC1CD129024E088A67CC74020BBEA63B139B22514A08798E3404DD"
            "EF9519B3CD3A431B302B0A6DF25F14374FE1356D6D51C245E485B576625E7EC6F44C42E9A637ED6B0BFF5CB6F406B7ED"
            "EE386BFB5A899FA5AE9F24117C4B1FE649286651ECE65381FFFFFFFFFFFFFFFF", 16)


def pump(a, b):
    try:
        while data := a.recv(65536):
            b.sendall(data)
    except OSError:
        pass
    for s in (a, b):
        try:
            s.shutdown(socket.SHUT_RDWR)
        except OSError:
            pass


def exactly(s, n):
    data = b""
    while len(data) < n:
        if not (more := s.recv(n - len(data))):
            raise OSError("it hung up")
        data += more
    return data


def login(s):
    s.sendall(b"RFB 003.889\n")
    version = exactly(s, 12)
    s.sendall(b"\2\36\43")                                      # as a Mac does: the account, or its own newer way (35)
    if (kind := exactly(s, 1)) != b"\36":
        raise OSError(f"it chose {kind}")
    secret = secrets.randbelow(PRIME - 3) + 2
    s.sendall(struct.pack(">HH", 2, 128) + PRIME.to_bytes(128, "big") + pow(2, secret, PRIME).to_bytes(128, "big"))
    box, theirs = exactly(s, 128), int.from_bytes(exactly(s, 128), "big")
    key = hashlib.md5(pow(theirs, secret, PRIME).to_bytes(128, "big")).hexdigest()
    clear = subprocess.run(["openssl", "enc", "-d", "-aes-128-ecb", "-nopad", "-K", key], input=box, capture_output=True, check=True).stdout
    user, password = (part.split(b"\0")[0].decode("utf-8", "replace") for part in (clear[:64], clear[64:]))
    good = [user, password] == sys.argv[1:3]
    print(f"{version!r}: {'let in' if good else 'refused'}: user {user!r}, password of {len(password)} characters", flush=True)
    s.sendall(struct.pack(">I", 0 if good else 1))
    if not good:
        s.sendall(struct.pack(">I", 21) + b"Authentication failed")
        raise OSError("wrong account")


def serve(s):
    try:
        login(s)
        far = socket.create_connection(("127.0.0.1", 5902), 5)
        far.settimeout(None)
        exactly(far, 12); far.sendall(b"RFB 003.008\n")
        exactly(far, exactly(far, 1)[0]); far.sendall(b"\1")
        exactly(far, 4)
    except OSError as e:
        print(e, flush=True)
        return s.close()
    threading.Thread(target=pump, args=(s, far), daemon=True).start()
    pump(far, s)


listen = socket.create_server(("10.0.2.2", 5900))
while True:
    threading.Thread(target=serve, args=(listen.accept()[0],), daemon=True).start()
