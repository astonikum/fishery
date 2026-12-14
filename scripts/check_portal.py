"""Bridge two isolated QEMU radios and verify repeated durable handoffs, including identical fish."""
from contextlib import ExitStack
from pathlib import Path
import os
import queue
import subprocess
import tempfile
import threading
import time

root = Path(__file__).resolve().parents[1]
qemu = os.environ.get("QEMU_ESP32", "qemu-system-xtensa")


def boot(stack, folder, events, index, profile):
    directory = root / ".build" / ("firmware-" + profile)
    data = bytearray(b"\xff" * 4194304)
    for line in (directory / "flash_args").read_text().splitlines()[1:]:
        offset, file = line.split()
        part = (directory / file).read_bytes()
        start = int(offset, 16)
        data[start:start + len(part)] = part
    flash = folder / f"{index}.bin"
    flash.write_bytes(data)
    guest = stack.enter_context(subprocess.Popen(
        [qemu, "-machine", "esp32", "-drive", f"file={flash},if=mtd,format=raw",
         "-display", "none", "-serial", "stdio", "-monitor", "none"],
        stdin=subprocess.PIPE, stdout=subprocess.PIPE))
    stack.callback(guest.terminate)

    def read():
        for line in guest.stdout:
            events.put((index, line.decode(errors="replace").strip()))
        events.put((index, "ERR QEMU stopped"))

    threading.Thread(target=read, daemon=True).start()
    return guest


def test(shared=False, rounds=1):
    with tempfile.TemporaryDirectory() as tmp, ExitStack() as stack:
        events = queue.Queue()
        guests = [boot(stack, Path(tmp), events, i, profile)
                  for i, profile in enumerate(["qemu", "qemu-dev"])]

        def send(i, text):
            guests[i].stdin.write((text + "\n").encode())
            guests[i].stdin.flush()

        initial, final, changed = {}, {}, set()
        completed = 0
        dropped = False
        deadline = time.monotonic() + 45 + rounds * 25
        kinds = []
        while time.monotonic() < deadline:
            i, line = events.get(timeout=max(1, deadline - time.monotonic()))
            assert not line.startswith(("ERR", "Guru", "PORTAL ERROR", "PORTAL REJECTED")), line
            if line.startswith("READY"):
                assert i not in initial, "unexpected reboot"
                send(i, "GET")
            elif line.startswith("FISH1"):
                if i not in initial and line == "FISH1:d2" + "0" * 31:
                    records = "".join(f"02{j:02x}2814000000{j:02x}{(0 if shared else i * 100) + j + 11:08x}0" for j in range(6))
                    send(i, f"PUT {line} FISH1{records}")
                    send(i, "GET")
                    continue
                records = line.split(":")[0][5:]
                entries = [records[j:j + 25] for j in range(0, len(records), 25)]
                if len(changed) == 2:
                    final[i] = entries
                    if len(final) == 2:
                        def traits(record):
                            # Only the high byte of the route seed may change for a twin.
                            return record[:16] + record[18:] if shared else record
                        assert sorted(map(traits, initial[0] + initial[1])) == sorted(map(traits, final[0] + final[1]))
                        assert abs(len(final[0]) - len(initial[0])) == 1
                        assert all(len({r[:24] for r in group}) == len(group) for group in final.values())
                        print("Handoff", completed + 1, [len(initial[j]) for j in range(2)],
                              "->", [len(final[j]) for j in range(2)], flush=True)
                        completed += 1
                        if completed == rounds:
                            break
                        initial, final, changed = final, {}, set()
                else:
                    initial[i] = entries
                    if len(initial) == 2:
                        for j, side in enumerate(["RIGHT", "LEFT"]):
                            send(j, f"RADIO_LINK {side} 50 06000000000{2-j} " + "12" * 16)
                            send(j, "PORTAL_RANGE 100 900")
            elif line.startswith("AIR TX "):
                raw = line[7:]
                kind = chr(int(raw[:2], 16))
                kinds.append(kind)
                if shared and kind == "A" and not dropped:
                    dropped = True  # The same F must be acknowledged without adding another fish.
                    continue
                if shared and kind == "Q":
                    # Simulate an account hello and a portal packet in one UART burst.
                    send(1-i, "AIR RX 68" + "00" * 34 + "\nAIR RX " + raw)
                else:
                    send(1-i, "AIR RX " + raw)
            elif line == "PORTAL CHANGED":
                changed.add(i)
                if len(changed) == 2:
                    send(0, "GET")
                    send(1, "GET")
        assert completed == rounds and set("QYFA") <= set(kinds), kinds
        if shared:
            assert dropped and kinds.count("F") > rounds


if __name__ == "__main__":
    test()
    test(shared=True, rounds=4)
