"""Bridge two isolated QEMU radios and verify an uncommanded, durable handoff."""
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


def test():
    with tempfile.TemporaryDirectory() as tmp, ExitStack() as stack:
        events = queue.Queue()
        guests = [boot(stack, Path(tmp), events, i, profile)
                  for i, profile in enumerate(["qemu", "qemu-dev"])]

        def send(i, text):
            guests[i].stdin.write((text + "\n").encode())
            guests[i].stdin.flush()

        initial, final, changed = {}, {}, set()
        deadline = time.monotonic() + 65
        kinds = []
        while time.monotonic() < deadline:
            i, line = events.get(timeout=max(1, deadline - time.monotonic()))
            assert not line.startswith(("ERR", "Guru", "PORTAL ERROR", "PORTAL REJECTED")), line
            if line.startswith("READY"):
                assert i not in initial, "unexpected reboot"
                send(i, "GET")
            elif line.startswith("FISH1"):
                if i not in initial and line == "FISH1:d2" + "0" * 31:
                    records = "".join(f"02{j:02x}2814000000{j:02x}{i * 100 + j + 11:08x}0" for j in range(6))
                    send(i, f"PUT {line} FISH1{records}")
                    send(i, "GET")
                    continue
                records = line.split(":")[0][5:]
                entries = [records[j:j + 25] for j in range(0, len(records), 25)]
                if len(changed) == 2:
                    final[i] = entries
                    if len(final) == 2:
                        break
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
                send(1-i, "AIR RX " + raw)
            elif line == "PORTAL CHANGED":
                changed.add(i)
                if len(changed) == 2:
                    send(0, "GET")
                    send(1, "GET")
        assert len(final) == 2 and set("QYFA") <= set(kinds), kinds
        assert sorted(initial[0] + initial[1]) == sorted(final[0] + final[1])
        assert abs(len(final[0]) - len(initial[0])) == 1
        print("Automatic handoff passed", [len(initial[i]) for i in range(2)],
              "->", [len(final[i]) for i in range(2)], "".join(kinds))


if __name__ == "__main__":
    test()
