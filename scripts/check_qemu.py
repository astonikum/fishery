"""Check ESP-IDF boot, LCD pixels, UART validation, and persistence across power loss."""
import json
import os
import re
from pathlib import Path
import socket
import subprocess
import sys
import tempfile
import time

root = Path(__file__).resolve().parents[1]
size = sys.argv[1] if len(sys.argv) > 1 else "240"
w, h = {"240": (240, 240), "135": (135, 240), "172": (172, 320)}[size]
dev = "--dev" in sys.argv[2:]
profile = ("qemu" if size == "240" else f"qemu-{size}") + ("-dev" if dev else "")
firmware = Path(os.environ.get("FISHERY_TEST_FIRMWARE", root / ".build" / f"firmware-{profile}")).resolve()
battery = int(os.environ.get("FISHERY_TEST_BATTERY", "100"))
qemu = os.environ.get("QEMU_ESP32", "qemu-system-xtensa")
esptool = os.environ.get("ESPTOOL", "esptool")


def wait_socket(name, process):
    for _ in range(250):
        if process.poll() is not None:
            raise RuntimeError(f"QEMU exited: {process.returncode}")
        sock = socket.socket(socket.AF_UNIX)
        try:
            sock.connect(str(name))
            sock.settimeout(65)
            return sock
        except (ConnectionRefusedError, FileNotFoundError):
            sock.close()
            time.sleep(0.04)
    raise TimeoutError(name)


def wait_line(port, prefix):
    recent = []
    try:
        for _ in range(250):
            data = port.readline()
            if not data:
                break
            line = data.decode(errors="replace").strip()
            if line.startswith(prefix):
                return line
            if line.startswith("ERR "):
                raise AssertionError(f"Expected {prefix!r}, received {line!r}")
            if line:
                recent.append(line)
    except TimeoutError as error:
        raise TimeoutError(f"Waiting for {prefix!r}. Recent UART: {recent[-90:]}") from error
    raise AssertionError(f"Expected {prefix!r}. Recent UART: {recent[-90:]}")


def boot(folder, flash, phase, previous=None, previous_uuid=None, saved_packets=None):
    uart = folder / f"uart-{phase}"
    qmp = folder / f"qmp-{phase}"
    command = [qemu, "-machine", "esp32", "-drive", f"file={flash},if=mtd,format=raw",
               "-display", "none", "-serial", f"unix:{uart},server=on,wait=on",
               "-qmp", f"unix:{qmp},server=on,wait=off", "-monitor", "none"]
    with subprocess.Popen(command) as process:
        try:
            with wait_socket(uart, process) as connection, connection.makefile("rb") as port:
                wait_line(port, "READY FISHERY/1")
                connection.sendall(b"INFO\nGET\n")
                assert wait_line(port, "INFO ").endswith(f"ST7789 {w}x{h} NVS=OK")
                snapshot = wait_line(port, "FISH1")
                def request(command, prefix):
                    connection.sendall((command + "\n").encode())
                    return wait_line(port, prefix)

                def keys(*values):
                    for key in values:
                        assert request(f"KEY {key}", "OK KEY ") == f"OK KEY {key}"

                def screen(name, language="EN", index=None, charge=battery):
                    state = request("UI", "UI ")
                    assert state.startswith(f"UI {name} {language} "), state
                    assert state.endswith(f"BATTERY={charge}"), state
                    if index is not None:
                        assert f"FISH={index} " in state, state

                device = request("DEVICE", "DEVICE ")
                version = "0.9.0-dev" if dev else "0.9.0"
                match = re.fullmatch("DEVICE FW=" + re.escape(version) + r" UUID=([0-9a-f]{8}-[0-9a-f]{4}-4[0-9a-f]{3}-[89ab][0-9a-f]{3}-[0-9a-f]{12}) USED=(\d+) FREE=(\d+)", device)
                assert match, device
                uuid, used, free = match.groups()
                assert int(used) > 0 and int(free) > int(used)
                radio_link = "RADIO_LINK RIGHT 40 020000000002 " + "12" * 16
                def packet(kind):
                    return bytes.fromhex(wait_line(port, f"AIR TX {ord(kind):02x}")[7:])
                def inject(data):
                    assert request("AIR RX " + data.hex(), "OK AIR") == "OK AIR"
                def with_kind(data, kind):
                    return bytes([ord(kind)]) + data[1:]

                if previous is not None:
                    assert snapshot == previous
                    assert request("GUIDE", "GUIDE ").startswith("GUIDE 6/24 ")
                    assert uuid == previous_uuid
                    screen("AQUARIUM", "RU", charge=73)
                    config = request("CONFIG", "CONFIG ")
                    assert "FLAGS=7 BATT=34,73" in config and "LIVE=73" in config, config
                    assert f"LCD={['240', '135', '172'].index(size)},18,23,5,16,17,21,19,3,7,24" in config, config
                    assert config.endswith("KEYS=25,26,27,5 PENDING=0"), config
                    assert request("WIFI LIST", "WIFI LIST ") == "WIFI LIST 2"
                    assert wait_line(port, "WIFI 1 ") == "WIFI 1 First network"
                    assert wait_line(port, "WIFI 2 ") == "WIFI 2 Second network"
                    assert request("WIFI READ", "WIFI READ ") == "WIFI READ 2"
                    assert wait_line(port, "WIFI SAVED 1 ") == (
                        f"WIFI SAVED 1 {b'First network'.hex()} {b'updated123'.hex()}")
                    assert wait_line(port, "WIFI SAVED 2 ") == f"WIFI SAVED 2 {b'Second network'.hex()} -"
                    sent, pending = saved_packets
                    assert request(radio_link, "PORTAL ") == "PORTAL LINKED"
                    assert packet("F") == pending  # Same transaction survives reboot.
                    inject(with_kind(pending, "A"))
                    wait_line(port, "PORTAL CHANGED")
                    fishes, decor = previous.split(":")
                    removed = fishes[:-25] + ":" + decor
                    assert request("GET", "FISH1") == removed
                    inject(sent)
                    assert packet("A") == with_kind(sent, "A")
                    assert request("GET", "FISH1") == removed  # A replay cannot resurrect a fish.
                    return
                assert snapshot == "FISH1:d2" + "0" * 31, snapshot
                # Exercise the new screen before loading a legacy six-fish fixture.
                keys("HOLD")
                if dev:
                    keys("LEFT")
                keys("OK")
                screen("FISHING")
                keys("LEFT", "RIGHT", "OK", "OK", "HOLD")
                screen("HOME")
                if dev:
                    keys("RIGHT")
                keys("HOLD")
                assert request("GET", "FISH1") == snapshot
                fixture = "FISH1" + "".join(f"02{i:02x}2814000000{i:02x}{i + 11:08x}0" for i in range(6))
                assert request(f"PUT {snapshot} {fixture}", "OK ") == "OK SAVED"
                assert request("CLOCK 1799971200 0", "OK CLOCK") == "OK CLOCK"
                assert request("GUIDE", "GUIDE ") == "GUIDE 6/24 BEST=0 NIGHT=1"
                assert request("CLOCK 1800014400 0", "OK CLOCK") == "OK CLOCK"
                assert request("GUIDE", "GUIDE ") == "GUIDE 6/24 BEST=0 NIGHT=0"
                keys("HOLD", "LEFT")
                if dev:
                    keys("LEFT")
                keys("OK")
                screen("BOOK")
                keys("LEFT", "OK", "RIGHT", "HOLD", "RIGHT")
                if dev:
                    keys("RIGHT")
                keys("HOLD", "OK", "OK", "RIGHT", "RIGHT", "OK")
                screen("BREED")
                keys("RIGHT", "OK")
                screen("COLLECTION", index=6)
                family = request("GET", "FISH1")
                assert family.startswith(fixture) and len(family) == len(fixture) + 25
                assert int(family[-15:-13], 16) & 128
                assert request(f"PUT {family} {fixture}", "OK ") == "OK SAVED"
                keys("HOLD")
                snapshot = fixture
                screen("AQUARIUM")
                keys("OK", "LEFT")
                screen("COLLECTION", index=5)
                keys("RIGHT", "OK")
                screen("ACTIONS", index=0)
                keys("OK", "LEFT", "OK")
                favored = snapshot[:29] + "1" + snapshot[30:]
                assert request("GET", "FISH1") == favored
                keys("RIGHT", "OK", "LEFT", "OK")
                remaining = "FISH1" + snapshot[30:]
                assert request("GET", "FISH1") == remaining
                keys("OK", "HOLD")
                screen("COLLECTION")
                keys("HOLD")
                screen("AQUARIUM")
                keys("HOLD")
                if dev:
                    keys("OK")
                    screen("SERIAL")
                    keys("OK", "LEFT", "RIGHT", "OK", "HOLD", "RIGHT", "OK")
                    screen("FLASH")
                    keys("RIGHT", "OK", "RIGHT")
                    assert "ITEM=1 " in request("UI", "UI ")
                    keys("OK", "HOLD")
                    assert request("GET", "FISH1") == remaining
                else:
                    keys("RIGHT", "RIGHT")
                keys("RIGHT", "RIGHT", "OK")
                screen("SETTINGS")
                keys("RIGHT", "OK")
                screen("SETTINGS", "RU")
                keys("RIGHT", "RIGHT", "OK")
                assert "ITEM=3 " in request("UI", "UI ")
                keys("HOLD", "LEFT" if dev else "RIGHT", "OK")
                screen("DEVICE", "RU")
                keys("RIGHT", "RIGHT", "OK")
                assert "ITEM=2 " in request("UI", "UI ")
                keys("LEFT", "LEFT")
                keys("OK")
                screen("DEVICE", "RU")
                assert request("KEY BAD", "ERR ") == "ERR KEY"
                legacy = "01001e110001019e000000071"
                # Persist an RGB Gradient fish alongside the existing and legacy fish.
                next_text = remaining[:13] + "0e" + remaining[15:] + legacy
                assert request(f"PUT FISH1 {next_text}", "ERR ") == "ERR STALE"
                assert request(f"PUT {remaining} FISH2", "ERR ") == "ERR FORMAT"
                assert request(f"PUT {remaining} {next_text}", "OK ") == "OK SAVED"
                assert request("GET", "FISH1") == next_text
                keys("HOLD", "HOLD")
                screen("AQUARIUM", "RU")

                assert request("SEND 1", "ERR ") == "ERR UNLINKED"
                assert request("LINK RIGHT 38", "OK ") == "OK LINKED"
                assert request("SEND 1", "OK ") == "OK SENDING"
                assert request("GET", "FISH1") == next_text
                record = wait_line(port, "FISH ")[5:]
                assert record == next_text[5:30]
                assert request("GET", "FISH1") == next_text
                assert request(f"RELEASE {record}", "OK ") == "OK RELEASED"
                assert request(f"RELEASE {record}", "OK ") == "OK RELEASED"
                assert request("GET", "FISH1") == "FISH1" + next_text[30:]
                assert request("LINK LEFT 61", "OK ") == "OK LINKED"
                assert request(f"RECEIVE {record}", "OK ") == "OK RECEIVED"
                assert request(f"RECEIVE {record}", "OK ") == "OK RECEIVED"
                next_text = "FISH1" + next_text[30:] + record
                assert request("GET", "FISH1") == next_text
                time.sleep((int(record[4:6], 16) // 2 + 8) / 8 + 0.2)
                keys("OK", "OK", "RIGHT", "OK")
                screen("ACTIONS", "RU", index=0)
                express = wait_line(port, "FISH ")[5:]
                assert express == next_text[5:30]
                assert request(f"RELEASE {express}", "OK ") == "OK RELEASED"
                screen("COLLECTION", "RU")
                assert request(f"RECEIVE {express} FAST", "OK ") == "OK RECEIVED"
                next_text = "FISH1" + next_text[30:] + express
                assert request("GET", "FISH1") == next_text
                time.sleep((int(express[4:6], 16) // 2 + 8) / 8 + 0.2)
                keys("HOLD")
                screen("AQUARIUM", "RU")

                keys("HOLD")
                if dev:
                    keys("RIGHT", "RIGHT", "RIGHT", "RIGHT", "OK")
                else:
                    keys("LEFT", "LEFT", "LEFT", "OK")
                screen("DECOR", "RU")
                keys("OK", "RIGHT", "HOLD")
                screen("DECOR", "RU")
                assert request("GET", "FISH1") == next_text
                keys("OK")
                screen("PLACE", "RU")
                keys("OK")
                screen("DECOR", "RU")
                with_decor = next_text + ":d1" + "33333333" + "000f" + "00" * 9
                assert request("GET", "FISH1") == with_decor

                keys("OK", "LEFT", "OK")
                assert request("GET", "FISH1") == next_text
                without_decor = next_text
                next_text += ":d1" + "53333333" + "000f" + "00" * 9
                assert request(f"PUT {without_decor} {next_text}", "OK ") == "OK SAVED"
                keys("LEFT", "LEFT", "LEFT", "LEFT", "OK")
                screen("PLACE", "RU")
                keys("OK")
                screen("DECOR", "RU")
                next_text = without_decor + ":d2" + "533333333" + "000fbf" + "00" * 8
                assert request("GET", "FISH1") == next_text
                keys("HOLD", "HOLD")
                screen("AQUARIUM", "RU")

                with wait_socket(qmp, process) as monitor, monitor.makefile("rwb") as stream:
                    assert "QMP" in json.loads(stream.readline())
                    def monitor_command(command, **arguments):
                        stream.write(json.dumps({"execute": command, "arguments": arguments}).encode() + b"\n")
                        stream.flush()
                        while True:
                            result = json.loads(stream.readline())
                            if "event" not in result:
                                assert "return" in result, result
                                return result["return"]
                    monitor_command("qmp_capabilities")
                    picture = folder / "aquarium.ppm"
                    for _ in range(50):
                        monitor_command("screendump", filename=str(picture))
                        header, dimensions, maxval, pixels = picture.read_bytes().split(b"\n", 3)
                        if (header, dimensions, maxval) == (b"P6", f"{w} {h}".encode(), b"255") and any(pixels):
                            suffix = "-battery" if battery != 100 else ""
                            destination = root / ".build" / f"aquarium-{profile}{suffix}.ppm"
                            destination.write_bytes(picture.read_bytes())
                            break
                        time.sleep(0.05)
                    else:
                        raise AssertionError("RGB framebuffer has no fish pixels")
                assert request("RADIO", "RADIO ") == "RADIO 020000000001"
                assert request(radio_link, "PORTAL ") == "PORTAL LINKED"
                assert request("PORTAL_RANGE 650 500", "PORTAL ") == "PORTAL RANGE INVALID"
                assert request("PORTAL_RANGE 125 875", "PORTAL ") == "PORTAL RANGE OK"
                assert request("PORTAL_RANGE 0 1000", "PORTAL ") == "PORTAL RANGE OK"
                assert request("SEND 1", "OK ") == "OK SENDING"
                sent = packet("F")
                assert sent[-25:].decode() == next_text[5:30]
                assert request("GET", "FISH1") == next_text  # Transmission alone cannot remove it.
                incorrect = bytes([ord("A"), sent[1] ^ 1]) + sent[2:]
                inject(incorrect)
                assert request("GET", "FISH1") == next_text
                inject(with_kind(sent, "A"))
                wait_line(port, "PORTAL CHANGED")
                fishes, decor = next_text.split(":")
                without = "FISH1" + fishes[30:]
                assert request("GET", "FISH1") == without + ":" + decor
                # The ACK commits immediately while the outgoing tail is still visible.
                assert request("SEND 1", "ERR ") == "ERR BUSY"
                time.sleep((int(sent[-21:-19], 16) // 2 + 8) / 8 + 0.2)
                inject(sent)
                assert packet("A") == with_kind(sent, "A")
                wait_line(port, "PORTAL CHANGED")
                next_text = without + sent[-25:].decode() + ":" + decor
                inject(sent)
                assert packet("A") == with_kind(sent, "A")
                assert request("GET", "FISH1") == next_text

                # Stand still long enough for the arrival, then start a second departure.
                time.sleep((int(sent[-25 + 4:-25 + 6], 16) // 2 + 8) / 8 + 0.2)
                assert request(f"SEND {(len(without) - 5) // 25 + 1}", "OK ") == "OK SENDING"
                pending = packet("F")
                assert pending[1:9] != sent[1:9]
                assert request("RADIO_UNLINK", "PORTAL ") == "PORTAL CLOSED"
                assert request("GET", "FISH1") == next_text
                assert request("CONFIG BATTERY 1 ADC 25 73", "ERR ") == "ERR CONFIG"
                assert request("CONFIG KEYS 1 26 27 5", "ERR ") == "ERR CONFIG"
                assert request("CONFIG KEYS 18 26 27 5", "ERR ") == "ERR CONFIG"
                assert request("CONFIG BATTERY 1 FIXED 34 73", "OK ") == "OK CONFIG REBOOT REQUIRED"
                assert request("CONFIG KEYS 25 26 27 5", "OK ") == "OK CONFIG REBOOT REQUIRED"
                display_profile = ['240', '135', '172'].index(size)
                assert request(f"CONFIG DISPLAY {display_profile} 18 23 5 16 17 21 20 3 7 24", "OK ") == "OK CONFIG REBOOT REQUIRED"
                config = request("CONFIG", "CONFIG ")
                assert config.endswith("PENDING=1")
                baseline = re.search(r"DATA=([0-9a-f]{38})", config)[1]
                updated = bytearray.fromhex(baseline)
                updated[7] = 19
                put = f"CONFIG PUT {baseline} {updated.hex()}"
                assert request(put, "OK ") == "OK CONFIG REBOOT REQUIRED"
                assert request(put, "ERR ") == "ERR STALE"
                assert request("WIFI ADD First network|secret123", "OK ") == "OK WIFI"
                assert request("WIFI ADD Obsolete|secret123", "OK ") == "OK WIFI"
                assert request("WIFI ADD Second network|", "OK ") == "OK WIFI"
                assert request("WIFI ADD First network|updated123", "OK ") == "OK WIFI"
                assert request("WIFI DEL 2", "OK ") == "OK WIFI"
                assert request("WIFI CHANGE 2 Temporary|different123", "OK ") == "OK WIFI"
                assert request("WIFI MOVE 2 1", "OK ") == "OK WIFI"
                assert request("WIFI LIST", "WIFI LIST ") == "WIFI LIST 2"
                assert wait_line(port, "WIFI 1 ") == "WIFI 1 Temporary"
                assert wait_line(port, "WIFI 2 ") == "WIFI 2 First network"
                assert request("WIFI MOVE 1 2", "OK ") == "OK WIFI"
                assert request("WIFI CHANGE 2 Second network|", "OK ") == "OK WIFI"
                assert request("WIFI ADD Invalid|short", "ERR ") == "ERR WIFI"
                assert request("WIFI LIST", "WIFI LIST ") == "WIFI LIST 2"
                assert wait_line(port, "WIFI 1 ") == "WIFI 1 First network"
                assert wait_line(port, "WIFI 2 ") == "WIFI 2 Second network"
                screen("AQUARIUM", "RU")
                return next_text, uuid, (sent, pending)
        finally:
            process.kill()


with tempfile.TemporaryDirectory(prefix="fishery-", dir="/tmp") as name:
    folder = Path(name)
    flash = folder / "flash.bin"
    subprocess.run([esptool, "--chip", "esp32", "merge-bin", "--fill-flash-size", "4MB",
                    "-o", str(flash), "@flash_args"], cwd=firmware, check=True)
    saved, uuid, packets = boot(folder, flash, "before")
    boot(folder, flash, "after", saved, uuid, packets)
    print("ESP32 display, menu controls, serial controls, radio transaction replay, settings, and flash persistence passed")
