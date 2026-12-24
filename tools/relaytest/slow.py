"""A slow line between the Mac and the PC: slow.py <port> <relay port> <kB per second towards the Mac>"""
import socket, sys, threading, time

port, relay, rate = int(sys.argv[1]), int(sys.argv[2]), int(sys.argv[3]) * 1000


def copy(source, target, limited):
    try:
        while data := source.recv(16384):
            target.sendall(data)
            if limited:
                time.sleep(len(data) / rate)
    except OSError:
        pass
    for end in (source, target):
        try:
            end.shutdown(socket.SHUT_RDWR)
        except OSError:
            pass


server = socket.create_server(("127.0.0.1", port))
while True:
    mac, _ = server.accept()
    pc = socket.create_connection(("127.0.0.1", relay))
    # Small buffers: otherwise the whole file waits in them
    mac.setsockopt(socket.SOL_SOCKET, socket.SO_SNDBUF, 65536)
    pc.setsockopt(socket.SOL_SOCKET, socket.SO_RCVBUF, 65536)
    threading.Thread(target=copy, args=(mac, pc, False), daemon=True).start()
    threading.Thread(target=copy, args=(pc, mac, True), daemon=True).start()
