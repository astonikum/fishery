import Darwin
import FishCore
import Foundation

final class Serial: ObservableObject {
    @Published private(set) var connected = false
    @Published private(set) var log: [String] = []
    @Published private(set) var info = ""
    @Published private(set) var snapshot: String?
    @Published private(set) var pending = false

    @Published private(set) var flashing = false
    @Published var path = ""
    @Published var draft = ""
    private let virtual: ((String) -> String)?

    init(virtual: ((String) -> String)? = nil) {
        self.virtual = virtual
        connected = virtual != nil
    }

    private var port: Int32 = -1
    private var reader: DispatchSourceRead?
    private var writer: DispatchSourceWrite?
    private var input = Data()
    private var discarding = false
    private var output = Data()
    private var intended: String?
    private var timer: Timer?

    static func ports() -> [String] {
        ((try? FileManager.default.contentsOfDirectory(atPath: "/dev")) ?? [])
            .filter { $0.hasPrefix("cu.") && !$0.hasPrefix("cu.Bluetooth") }
            .sorted().map { "/dev/" + $0 }
    }

    func connect(_ path: String) {
        guard virtual == nil, !flashing else { return }
        disconnect()
        let fd = open(path, O_RDWR | O_NOCTTY | O_NONBLOCK)
        guard fd >= 0 else { fail("Couldn't open port"); return }
        guard flock(fd, LOCK_EX | LOCK_NB) == 0 else {
            fail("Port is busy")
            close(fd)
            return
        }
        var settings = termios()
        guard tcgetattr(fd, &settings) == 0 else { fail("Couldn't configure port"); close(fd); return }
        cfmakeraw(&settings)
        cfsetspeed(&settings, speed_t(B115200))
        settings.c_cflag |= UInt(CLOCAL | CREAD)
        settings.c_cflag &= ~UInt(HUPCL | CRTSCTS)
        guard tcsetattr(fd, TCSANOW, &settings) == 0 else {
            fail("Couldn't set 115200 8N1")
            close(fd)
            return
        }
        port = fd
        connected = true
        append("Connected to \(path)")
        let source = DispatchSource.makeReadSource(fileDescriptor: fd, queue: .main)
        source.setEventHandler { [weak self] in self?.readPort() }
        reader = source
        source.resume()
        send("INFO")
    }

    func disconnect() {
        reader?.cancel()
        reader = nil
        writer?.cancel()
        writer = nil
        if port >= 0 { close(port) }
        port = -1
        connected = false
        info = ""
        snapshot = nil
        input.removeAll()
        output.removeAll()
        discarding = false
        finish()
    }

    func readSnapshot() {
        guard connected, !pending else { return }
        snapshot = nil
        wait()
        send("GET")
    }

    func writeSnapshot(_ text: String) {
        guard connected, !pending, let snapshot else { return }
        intended = text
        wait()
        send("PUT \(snapshot) \(text)")
    }

    func upload(panel: Int, to path: String) {
        guard (0..<3).contains(panel), !flashing else { return }
        let buildRoot = Bundle.main.bundleURL.deletingLastPathComponent()
        let profile = [240, 135, 172][panel]
        let firmware = buildRoot.appendingPathComponent("firmware-\(profile)")
        guard FileManager.default.fileExists(atPath: firmware.appendingPathComponent("flash_args").path) else {
            append("Build this profile with scripts/build-firmware.sh \(profile)")
            return
        }
        guard let tool = Self.esptool(at: buildRoot) else {
            append("Run scripts/app.sh from the ESP-IDF environment to use esptool.")
            return
        }

        disconnect()
        let job = Process()
        let stream = Pipe()
        job.executableURL = URL(fileURLWithPath: tool)
        job.currentDirectoryURL = firmware
        job.arguments = ["--chip", "esp32", "--port", path, "--baud", "115200",
                         "write_flash", "@flash_args"]
        job.standardOutput = stream
        job.standardError = stream
        append("Flashing ST7789 \(profile) → \(path)")
        do {
            try job.run()
            flashing = true
            DispatchQueue.global(qos: .utility).async {
                let report = stream.fileHandleForReading.readDataToEndOfFile()
                job.waitUntilExit()
                let result = job.terminationStatus
                DispatchQueue.main.async {
                    for line in String(decoding: report, as: UTF8.self).split(whereSeparator: \.isNewline).suffix(60) {
                        self.append(String(line))
                    }
                    self.flashing = false
                    self.append(result == 0 ? "Firmware written." : "Flashing failed (\(result)).")
                }
            }
        } catch {
            append(error.localizedDescription)
        }
    }

    static func esptool(at buildRoot: URL) -> String? {
        let local = buildRoot.appendingPathComponent("idf-venv/bin/esptool")
        let configured = Bundle.main.object(forInfoDictionaryKey: "FisheryEsptool") as? String
        let paths = [local.path, configured, "/opt/homebrew/bin/esptool", "/usr/local/bin/esptool"].compactMap { $0 }
        return paths.first(where: { FileManager.default.isExecutableFile(atPath: $0) })
    }

    private func wait() {
        pending = true
        timer = Timer.scheduledTimer(withTimeInterval: 4, repeats: false) { [weak self] _ in
            self?.append("No response. Reconnect the port.")
            self?.disconnect()
        }
    }

    private func finish() {
        intended = nil
        pending = false
        timer?.invalidate()
        timer = nil
    }

    func sendCommand(_ line: String) {
        let line = line.trimmingCharacters(in: .whitespacesAndNewlines)
        guard connected, !pending, !line.isEmpty,
              line.utf8.count <= 2 * Int(FISH_SNAPSHOT_CAP) + 4,
              line.utf8.allSatisfy({ (32...126).contains($0) }) else { return }
        if line == "GET" {
            readSnapshot()
        } else if line.hasPrefix("PUT ") && virtual != nil {
            send(line)
            if let current = virtual?("GET"), Collection.decode(current) != nil { snapshot = current }
        } else {
            send(line)
        }
    }

    private func send(_ line: String) {
        guard connected else { return }
        if line.hasPrefix("WIFI ") {
            append("› WIFI [credentials]")
        } else {
            append("› " + (line.hasPrefix("PUT ") ? "PUT [collection]" : line))
        }
        if let virtual {
            receive(virtual(line))
            return
        }
        output.append(contentsOf: (line + "\n").utf8)
        if writer == nil {
            let source = DispatchSource.makeWriteSource(fileDescriptor: port, queue: .main)
            source.setEventHandler { [weak self] in self?.flush() }
            writer = source
            source.resume()
        }
    }

    private func flush() {
        let count = output.withUnsafeBytes { Darwin.write(port, $0.baseAddress, $0.count) }
        if count > 0 { output.removeFirst(count) }
        if count < 0 && errno != EAGAIN && errno != EINTR {
            fail("Couldn't write to port")
            disconnect()
        }
        if output.isEmpty {
            writer?.cancel()
            writer = nil
        }
    }

    private func readPort() {
        var bytes = [UInt8](repeating: 0, count: 4096)
        let count = Darwin.read(port, &bytes, bytes.count)
        guard count > 0 else {
            if count == 0 || (errno != EAGAIN && errno != EINTR) {
                append("Port disconnected.")
                disconnect()
            }
            return
        }
        for byte in bytes.prefix(count) {
            if byte == 10 {
                if !discarding {
                    receive(String(decoding: input, as: UTF8.self).trimmingCharacters(in: .controlCharacters))
                }
                input.removeAll(keepingCapacity: true)
                discarding = false
            } else if input.count == 4096 {
                discarding = true
            } else if !discarding {
                input.append(byte)
            }
        }
    }

    private func receive(_ line: String) {
        guard !line.isEmpty else { return }
        let decoded = Collection.decode(line)
        append(decoded.map { "‹ Fish read: \($0.count)" } ?? "‹ " + line)
        if line.hasPrefix("INFO ") { info = String(line.dropFirst(5)) }
        if line == "READY FISHERY/1" {
            snapshot = nil
            finish()
            send("INFO")
        } else if pending {
            if decoded != nil && intended == nil {
                snapshot = line
                draft = line
                finish()
            } else if line == "OK SAVED", let intended {
                snapshot = intended
                finish()
            } else if line.hasPrefix("ERR ") {
                snapshot = nil
                finish()
            }
        }
    }

    private func fail(_ action: String) {
        append("\(action): \(String(cString: strerror(errno)))")
    }

    func append(_ line: String) {
        log.append(line)
        if log.count > 240 { log.removeFirst(log.count - 240) }
    }
}
