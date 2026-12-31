"""relay.py HOST PORT: a real computer takes the place of the test computer. What the Pi sends to 10.0.2.2:5900 goes there, and back."""
import socket, sys, threading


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


listen = socket.create_server(("10.0.2.2", 5900))
while True:
    near, _ = listen.accept()
    try:
        far = socket.create_connection((sys.argv[1], int(sys.argv[2])), 5)
    except OSError as e:
        print(e, flush=True)
        near.close()
        continue
    far.settimeout(None)
    for pair in ((near, far), (far, near)):
        threading.Thread(target=pump, args=pair, daemon=True).start()
