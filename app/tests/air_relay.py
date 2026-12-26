"""Bad WiFi between the FM-1 and the Brick: a third of the packets lost, some twice, some late. Once the FM-1 asks for the song
(channel 8, note 26) the WiFi is gone for good. Usage: air_relay.py LISTEN TO LOSS"""
import heapq, random, select, socket, sys, time
listen, to, loss = int(sys.argv[1]), int(sys.argv[2]), float(sys.argv[3])
random.seed(7); a = socket.socket(socket.AF_INET, socket.SOCK_DGRAM); a.bind(("127.0.0.1", listen)); b = socket.socket(socket.AF_INET, socket.SOCK_DGRAM); b.bind(("127.0.0.1", 0))
who, q, n, cut, lost = None, [], 0, False, 0
while True:
    r = select.select([a, b], [], [], .002)[0]
    for s in r:
        d, f = s.recvfrom(2048)
        if s is a:
            who = f
            if d[4:5] == b"K" and any(d[10 + 3 * i:12 + 3 * i] == b"\x97\x1a" for i in range(d[9])): cut = True
        if cut: continue
        for _ in range(2 if random.random() < .1 else 1):
            if random.random() < loss: lost += 1; continue
            n += 1; heapq.heappush(q, (time.time() + (random.random() * .06 if random.random() < .2 else 0), n, s is a, d))
    while q and q[0][0] <= time.time():
        _, _, up, d = heapq.heappop(q)
        if up: b.sendto(d, ("127.0.0.1", to))
        elif who: a.sendto(d, who)
