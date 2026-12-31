"""ports.py ADDRESS: knocks at every TCP port of the Pi, 1 to 65535, from the other end of its cable. Ends with 0 if all of them are closed."""
import asyncio, sys

open_, silent = [], []


async def knock(port, room):
    async with room:
        for _ in range(3):                                      # a packet may get lost
            try:
                _, line = await asyncio.wait_for(asyncio.open_connection(sys.argv[1], port), 5)
                line.close()
                return open_.append(port)
            except ConnectionRefusedError:
                return
            except (TimeoutError, OSError):
                pass
        silent.append(port)


async def main():
    room = asyncio.Semaphore(400)
    await asyncio.gather(*(knock(port, room) for port in range(1, 65536)))


asyncio.run(main())
print(f"65535 TCP ports: {len(open_)} open, {len(silent)} without an answer, {65535 - len(open_) - len(silent)} closed", *open_[:20])
sys.exit(bool(open_ or silent))
