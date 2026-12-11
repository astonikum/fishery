import Darwin
import FishCore
import Foundation

final class Serial: ObservableObject {
    @Published private(set) var connected = false
    @Published private(set) var log: [String] = []
    @Published private(set) var receivedText = ""
    @Published private(set) var deviceReport: DeviceReport?
    @Published var baudRate = 115200

    struct DeviceReport {
        let version, uuid: String
        let used, free: Int
    }

    private var receivedBytes = Data()
    private static let receiveHistory = 256 * 1024
    @Published private(set) var info = ""
    @Published private(set) var radioAddress: String?
    @Published private(set) var snapshot: String?
    @Published private(set) var pending = false

    @Published private(set) var flashing = false
    @Published var path = ""
    @Published var draft = ""
    private let virtual: ((String) -> String)?
    private let guestSend: ((String) -> Void)?

    init(virtual: ((String) -> String)? = nil) {
        self.virtual = virtual
        guestSend = nil
        connected = virtual != nil
    }

    init(guestSend: @escaping (String) -> Void) {
        virtual = nil
        self.guestSend = guestSend
    }

    func guestStopped() {
        if draft == snapshot { draft = "" }
        disconnect()
    }

    func receiveGuest(_ bytes: Data) { ingest(bytes) }

    private var port: Int32 = -1
    private var reader: DispatchSourceRead?
    private var writer: DispatchSourceWrite?
    private var input = Data()
    private var discarding = false
    private var output = Data()
    private var intended: String?
    private var timer: Timer?
    private var portalCommand: String?
    private var portalConfirmed = false
    private var nextPortalRequest: TimeInterval = 0
    private var portalSnapshotNeeded = false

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
        cfsetspeed(&settings, speed_t(baudRate))
        settings.c_cflag |= UInt(CLOCAL | CREAD)
        settings.c_cflag &= ~UInt(HUPCL | CRTSCTS)
        guard tcsetattr(fd, TCSANOW, &settings) == 0 else {
            fail("Couldn't set \(baudRate) 8N1")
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
        send("RADIO")
        send("DEVICE")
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
        radioAddress = nil
        deviceReport = nil
        portalCommand = nil
        portalConfirmed = false
        nextPortalRequest = 0
        portalSnapshotNeeded = false
        snapshot = nil
        input.removeAll()
        output.removeAll()
        discarding = false
        finish()
    }

    func readSnapshot(preserveDraft: Bool = false) {
        guard connected, !pending else { return }
        if preserveDraft && !draft.isEmpty && draft != snapshot { return }
        if !preserveDraft { snapshot = nil }
        wait()
        send("GET")
    }

    func updatePortal(_ command: String?) {
        guard virtual == nil, connected else { return }
        if command != portalCommand {
            send("RADIO_UNLINK")
            portalCommand = command
            portalConfirmed = false
            nextPortalRequest = 0
        }
        let now = ProcessInfo.processInfo.systemUptime
        if let command, !portalConfirmed, now >= nextPortalRequest {
            nextPortalRequest = now + 1
            send(command)
        }
        if portalSnapshotNeeded, !pending, draft.isEmpty || draft == snapshot {
            portalSnapshotNeeded = false
            readSnapshot(preserveDraft: true)
        }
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

        runFlash(tool: tool, path: path, directory: firmware, arguments: ["@flash_args"],
                 label: "Flashing ST7789 \(profile) → \(path)")
    }

    func upload(image: FirmwareImage, offset: Int, to path: String) throws {
        guard !flashing, !pending, !path.isEmpty else { throw FirmwareError("Select an available USB port.") }
        guard let tool = Self.esptool(at: FirmwareImage.buildRoot) else {
            throw FirmwareError("Install esptool or launch Fishery from scripts/app.sh.")
        }
        let directory = FileManager.default.temporaryDirectory.appendingPathComponent(UUID().uuidString)
        try FileManager.default.createDirectory(at: directory, withIntermediateDirectories: false)
        do {
            try image.data.write(to: directory.appendingPathComponent("firmware.bin"))
        } catch {
            try? FileManager.default.removeItem(at: directory)
            throw error
        }
        runFlash(tool: tool, path: path, directory: directory,
                 arguments: [String(format: "0x%x", offset), "firmware.bin"],
                 label: "Flashing \(image.name) → \(path)", temporary: true)
    }

    private func runFlash(tool: String, path: String, directory: URL, arguments: [String],
                          label: String, temporary: Bool = false) {
        disconnect()
        let job = Process()
        let stream = Pipe()
        job.executableURL = URL(fileURLWithPath: tool)
        job.currentDirectoryURL = directory
        job.arguments = ["--chip", "esp32", "--port", path, "--baud", "115200", "write_flash"] + arguments
        job.standardOutput = stream
        job.standardError = stream
        append(label)
        do {
            try job.run()
            flashing = true
            DispatchQueue.global(qos: .utility).async {
                let report = stream.fileHandleForReading.readDataToEndOfFile()
                job.waitUntilExit()
                let result = job.terminationStatus
                if temporary { try? FileManager.default.removeItem(at: directory) }
                DispatchQueue.main.async {
                    for line in String(decoding: report, as: UTF8.self).split(whereSeparator: \.isNewline).suffix(60) {
                        self.append(String(line))
                    }
                    self.flashing = false
                    self.append(result == 0 ? "Firmware written." : "Flashing failed (\(result)).")
                }
            }
        } catch {
            if temporary { try? FileManager.default.removeItem(at: directory) }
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
            self?.append("No response to the flash command. Serial is still open.")
            self?.snapshot = nil
            self?.finish()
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
        } else if line.hasPrefix("RADIO_LINK ") {
            append("› RADIO_LINK [peer and key]")
        } else {
            append("› " + (line.hasPrefix("PUT ") ? "PUT [collection]" : line))
        }
        if let virtual {
            let response = virtual(line)
            capture(Data((response + "\n").utf8))
            receive(response)
            return
        }
        if let guestSend {
            guestSend(line)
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
        ingest(Data(bytes.prefix(count)))
    }

    private func ingest(_ bytes: Data) {
        capture(bytes)
        for byte in bytes {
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

    var receivedHex: String {
        stride(from: 0, to: receivedBytes.count, by: 16).map { offset in
            receivedBytes.dropFirst(offset).prefix(16).map { String(format: "%02X", $0) }.joined(separator: " ")
        }.joined(separator: "\n")
    }

    func clearReceived() {
        receivedBytes.removeAll(keepingCapacity: true)
        receivedText = ""
    }

    private func capture(_ bytes: Data) {
        receivedBytes.append(bytes)
        let excess = receivedBytes.count - Self.receiveHistory
        if excess > 0 { receivedBytes.removeFirst(excess) }
        receivedText = String(decoding: receivedBytes, as: UTF8.self)
    }

    private func receive(_ line: String) {
        guard !line.isEmpty else { return }
        let decoded = Collection.decode(line)
        append(decoded.map { "‹ Fish read: \($0.count)" } ?? "‹ " + line)
        if line.hasPrefix("INFO ") { info = String(line.dropFirst(5)) }
        if line.hasPrefix("DEVICE ") {
            let fields = line.split(separator: " ")
            if fields.count == 5, fields[1].hasPrefix("FW="), fields[2].hasPrefix("UUID="),
               fields[3].hasPrefix("USED="), fields[4].hasPrefix("FREE="),
               let used = Int(fields[3].dropFirst(5)), let free = Int(fields[4].dropFirst(5)) {
                deviceReport = DeviceReport(version: String(fields[1].dropFirst(3)),
                                            uuid: String(fields[2].dropFirst(5)), used: used, free: free)
            }
        }
        if line.hasPrefix("RADIO ") {
            let address = String(line.dropFirst(6))
            radioAddress = address.utf8.count == 12 && address.utf8.allSatisfy {
                (48...57).contains($0) || (97...102).contains($0)
            } ? address : nil
        }
        if line == "PORTAL LINKED" { portalConfirmed = true }
        if line == "PORTAL CLOSED" || line.hasPrefix("PORTAL ERROR") { portalConfirmed = false }
        if line == "PORTAL CHANGED" { portalSnapshotNeeded = true }
        if line == "READY FISHERY/1" {
            if guestSend != nil {
                if draft == snapshot { draft = "" }
                connected = true
            }
            snapshot = nil
            radioAddress = nil
            portalCommand = nil
            portalConfirmed = false
            nextPortalRequest = 0
            finish()
            send("INFO")
            if guestSend == nil { send("RADIO") }
            send("DEVICE")
            if guestSend != nil {
                readSnapshot(preserveDraft: true)
            } else {
                portalSnapshotNeeded = true
            }
        } else if guestSend != nil && (line == "FLASH CHANGED" || line == "PORTAL CHANGED") {
            readSnapshot(preserveDraft: true)
        } else if pending {
            if decoded != nil && intended == nil {
                snapshot = line
                draft = line
                finish()
                send("DEVICE")
            } else if line == "OK SAVED", let intended {
                snapshot = intended
                finish()
                send("DEVICE")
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
