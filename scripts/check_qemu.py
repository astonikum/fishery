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
profile = "qemu" if size == "240" else f"qemu-{size}"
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


def boot(folder, flash, phase, previous=None, previous_uuid=None):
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

                def screen(name, language="EN", index=None):
                    state = request("UI", "UI ")
                    assert state.startswith(f"UI {name} {language} "), state
                    assert state.endswith(f"BATTERY={battery}"), state
                    if index is not None:
                        assert f"FISH={index} " in state, state

                device = request("DEVICE", "DEVICE ")
                match = re.fullmatch(r"DEVICE FW=0\.3\.0 UUID=([0-9a-f]{8}-[0-9a-f]{4}-4[0-9a-f]{3}-[89ab][0-9a-f]{3}-[0-9a-f]{12}) USED=(\d+) FREE=(\d+)", device)
                assert match, device
                uuid, used, free = match.groups()
                assert int(used) > 0 and int(free) > int(used)
                if previous is not None:
                    assert snapshot == previous
                    assert uuid == previous_uuid
                    screen("AQUARIUM", "RU")
                    return
                assert len(snapshot) == 155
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
                keys("HOLD", "RIGHT", "OK")
                screen("SETTINGS")
                keys("RIGHT", "OK")
                screen("SETTINGS", "RU")
                keys("HOLD", "RIGHT", "OK")
                screen("DEVICE", "RU")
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

                keys("HOLD", "RIGHT", "OK")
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
                keys("LEFT", "OK")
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
                return next_text, uuid
        finally:
            process.kill()


with tempfile.TemporaryDirectory(prefix="fishery-", dir="/tmp") as name:
    folder = Path(name)
    flash = folder / "flash.bin"
    subprocess.run([esptool, "--chip", "esp32", "merge-bin", "--fill-flash-size", "4MB",
                    "-o", str(flash), "@flash_args"], cwd=firmware, check=True)
    saved, uuid = boot(folder, flash, "before")
    boot(folder, flash, "after", saved, uuid)
    print("ESP32 display, menu controls, serial fish transfer, and flash/language/decor/UUID persistence passed")
