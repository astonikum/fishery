"""Run three independent ESP32 guests, bridging AIR and encrypted LAN packets."""
import os
from pathlib import Path
import subprocess
import tempfile
import time
from contextlib import ExitStack

root = Path(__file__).resolve().parents[1]
firmware = root / ".build/firmware-qemu"
qemu = os.getenv("QEMU_ESP32", root / ".build/esp-qemu/qemu/bin/qemu-system-xtensa")


class Guest:
    def __init__(self, path):
        if not path.exists():
            subprocess.run([os.getenv("ESPTOOL", "esptool"), "--chip", "esp32", "merge-bin",
                            "--fill-flash-size", "4MB", "-o", str(path), "@flash_args"],
                           cwd=firmware, check=True, stdout=subprocess.DEVNULL)
        self.job = subprocess.Popen([qemu, "-machine", "esp32", "-drive", f"file={path},if=mtd,format=raw",
                                     "-display", "none", "-serial", "stdio", "-monitor", "none"],
                                    stdin=subprocess.PIPE, stdout=subprocess.PIPE)
        stack.callback(self.stop)
        self.air = []
        self.lan = []
        self.read("READY")

    def stop(self):
        self.job.terminate()
        self.job.wait(timeout=10)

    def read(self, prefix):
        for raw in self.job.stdout:
            line = raw.decode(errors="replace").strip()
            if line.startswith(prefix):
                return line
            if line.startswith("LAN TX "):
                self.lan.append(line[7:])
            if line.startswith("AIR TX "):
                self.air.append(line[7:])
            if line.startswith(("ERR", "Guru", "abort", "assert", "Rebooting")):
                raise RuntimeError(line)
        raise EOFError(prefix)

    def cmd(self, line, prefix="OK"):
        self.job.stdin.write((line + "\n").encode())
        self.job.stdin.flush()
        return self.read(prefix)

    def keys(self, *values):
        for key in values:
            self.cmd("KEY " + key)

    def menu(self):
        self.keys("HOLD", "RIGHT", "RIGHT", "RIGHT", "OK")
        assert self.cmd("UI", "UI").startswith("UI SOCIAL")

    def state(self):
        return self.cmd("SOCIAL", "SOCIAL")

    def link(self):
        self.air.clear()
        self.cmd("RADIO_LINK LEFT 50 020000000002 " + "12" * 16, "PORTAL LINKED")


def exchange(a, b, expected_a, expected_b):
    end = time.monotonic() + 30
    while time.monotonic() < end:
        for src, dst in [(a, b), (b, a)]:
            packets, src.air = src.air, []
            for p in packets:
                dst.cmd("AIR RX " + p)
        sa, sb = a.state(), b.state()
        if expected_a in sa and expected_b in sb:
            return
        time.sleep(.04)
    raise AssertionError((sa, sb))


with tempfile.TemporaryDirectory() as folder, ExitStack() as stack:
    paths = [Path(folder) / str(i) for i in range(3)]
    a, b, c = map(Guest, paths)
    empty = a.cmd("GET", "FISH1")
    fixture = "FISH1" + "".join(f"02{i:02x}2814000000{i:02x}{i + 11:08x}0" for i in range(6))
    a.cmd(f"PUT {empty} {fixture}")
    for g in (a, b, c):
        g.menu()
    a.keys("OK")
    c.keys("OK")
    assert "ACTIVE=1" in a.state()
    # Open My name, enter AB, save and return to My fish.
    a.keys("LEFT","OK","OK","OK","OK","RIGHT","OK","LEFT","OK","RIGHT")
    assert a.cmd("NICK 0","NICK") == "NICK 0 LAN=0 NAME=AB ALIAS="
    a.link()
    b.link()
    b.keys("RIGHT", "OK")
    exchange(a, b, "PROMPT=1", "WAIT=1")
    a.keys("OK")
    exchange(a, b, "PROMPT=0", "ACTIVE=0 WAIT=0")
    b.keys("OK")
    exchange(a, b, "PROMPT=1", "WAIT=1")
    a.keys("LEFT", "OK")
    exchange(a, b, "OWN=6", "ACTIVE=1 WAIT=0 PROMPT=0 FRIENDS=0 OWN=6")
    assert b.cmd("GET", "FISH1") == empty
    # The guide is a separate encrypted account page. Keep exchanging
    # until that page arrives after the live tank.
    end = time.monotonic() + 40
    while "GUIDE 6/" not in b.cmd("GUIDE","GUIDE"):
        assert time.monotonic() < end
        exchange(a,b,"OWN=6","OWN=6")
        time.sleep(.08)
    b.cmd("RADIO_UNLINK", "PORTAL CLOSED")
    a.cmd("RADIO_UNLINK", "PORTAL CLOSED")
    b.stop()
    b = Guest(paths[1])
    assert "ACTIVE=1 WAIT=0 PROMPT=0 FRIENDS=0 OWN=6" in b.state()
    assert "GUIDE 6/" in b.cmd("GUIDE","GUIDE")
    assert "NAME=AB " in b.cmd("NICK 0","NICK")
    a.link()
    c.link()
    c.keys("RIGHT", "OK")
    exchange(a, c, "PROMPT=1", "WAIT=1")
    a.keys("RIGHT", "OK")
    exchange(a, c, "FRIENDS=1", "FRIENDS=1 OWN=0 OTHER=6")
    assert c.cmd("GET", "FISH1") == empty
    assert "GUIDE 0/" in c.cmd("GUIDE","GUIDE")
    a.cmd("RADIO_UNLINK", "PORTAL CLOSED")
    c.cmd("RADIO_UNLINK", "PORTAL CLOSED")
    a.cmd(f"PUT {fixture} {empty}")
    a.link()
    b.link()
    exchange(a, b, "OWN=0", "FRIENDS=1 OWN=0")
    a.cmd("RADIO_UNLINK", "PORTAL CLOSED")
    b.cmd("RADIO_UNLINK", "PORTAL CLOSED")
    a.lan.clear()
    a.cmd(f"PUT {empty} {fixture}")
    end = time.monotonic() + 30
    while time.monotonic() < end:
        a.state()
        for packet in a.lan:
            bad = packet[:-1] + ("0" if packet[-1] != "0" else "1")
            b.job.stdin.write(("LAN RX " + bad + "\n").encode())
            assert "OWN=0" in b.state()
            b.job.stdin.write(("LAN RX " + packet + "\n").encode())
            if "OWN=6" in b.state():
                break
        if "OWN=6" in b.state():
            break
        a.lan.clear()
        time.sleep(.1)
    assert "OWN=6" in b.state()
    assert "LAN=0" in c.cmd("NICK 1","NICK")
    a.lan.clear()
    end = time.monotonic() + 40
    while time.monotonic() < end:
        a.state()
        for packet in a.lan:
            c.job.stdin.write(("LAN RX " + packet + "\n").encode())
        a.lan.clear()
        if "LAN=1 NAME=AB " in c.cmd("NICK 1","NICK"):
            break
        time.sleep(.1)
    else:
        raise AssertionError(c.cmd("NICK 1","NICK"))
    c.keys("RIGHT","OK","OK","OK","OK","LEFT","OK")
    assert "NAME=AB ALIAS=A" in c.cmd("NICK 1","NICK")
    assert "NAME=AB ALIAS=" in a.cmd("NICK 0","NICK")
    # No more peer traffic. The LAN badge expires without a reboot.
    deadline = time.monotonic() + 40
    while "LAN=1" in c.cmd("NICK 1","NICK"):
        assert time.monotonic() < deadline
        time.sleep(.5)
    c.stop()
    c = Guest(paths[2])
    assert c.cmd("NICK 1","NICK") == "NICK 1 LAN=0 NAME=AB ALIAS=A"
    print("Login, denial, reboot, friendship, guide, authenticated LAN, nickname sync and local alias passed")
