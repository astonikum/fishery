"""Route real UART traffic between three isolated guests through both middle ports."""
from check_portal import ExitStack, Path, boot, queue, tempfile, time


def test_chain():
    with tempfile.TemporaryDirectory() as tmp, ExitStack() as stack:
        events = queue.Queue()
        guests = [boot(stack, Path(tmp), events, i, "qemu") for i in range(3)]

        def send(i, command):
            guests[i].stdin.write((command + "\n").encode())
            guests[i].stdin.flush()

        peers = {(0, False):(1, False), (1, False):(0, False),
                 (1, True):(2, False), (2, False):(1, True)}
        ready, linked, changes = set(), set(), [0]*3
        records = "".join(f"02{j:02x}2814000000{j:02x}{j + 11:08x}0" for j in range(12))
        deadline = time.monotonic() + 150
        while time.monotonic() < deadline:
            i, line = events.get(timeout=30)
            assert not line.startswith(("ERR", "Guru", "PORTAL ERROR", "PORTAL REJECTED", "abort")), line
            if line.startswith("READY"):
                assert i not in ready
                ready.add(i)
                if len(ready)==3:
                    send(1,"GET")
            elif line.startswith("FISH1"):
                send(1,f"PUT {line} FISH1{records}")
            elif line.startswith("OK SAVED"):
                send(1,"RADIO_MAIN LEFT 50 060000000001 " + "12"*16)
                send(1,"RADIO_NEXT RIGHT 50 060000000003 " + "34"*16)
            elif line == "PORTAL PAIRED":
                send(0,"RADIO_LINK RIGHT 50 060000000002 " + "12"*16)
                send(2,"RADIO_LINK LEFT 50 060000000002 " + "34"*16)
            elif line == "PORTAL LINKED":
                linked.add(i)
            elif line.startswith(("AIR TX ","AIR T2 ")):
                j, secondary = peers[i,line.startswith("AIR T2 ")]
                if j not in linked:
                    continue
                send(j, ("AIR R2 " if secondary else "AIR RX ") + line[7:])
            elif line == "PORTAL CHANGED":
                changes[i] += 1
                if min(changes) >= 1 and changes[1] == changes[0]+changes[2]:
                    assert len(linked)==3
                    print("Three screens, changes per tank",changes)
                    return
        raise AssertionError(changes)


if __name__ == "__main__":
    test_chain()
