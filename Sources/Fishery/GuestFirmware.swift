import AppKit
import Darwin
import Foundation

final class QEMUScreen: ObservableObject {
    @Published fileprivate(set) var frame: CGImage?
}

@MainActor
final class GuestFirmware: ObservableObject {
    nonisolated static let capacity = 4 * 1024 * 1024
    nonisolated static let firstSlot = 0x120000..<0x280000

    @Published private(set) var installed: Bool
    @Published private(set) var running = false
    @Published private(set) var installing = false
    @Published private(set) var console = ""
    let screen = QEMUScreen()
    var frame: CGImage? { screen.frame }
    lazy var serial = Serial(guestSend: { [weak self] line in
        DispatchQueue.main.async { self?.send(line) }
    })
    @Published private(set) var hasDisplay = false
    @Published private(set) var bootIssue: String?
    private var display: QEMUDisplay?
    private var bootLog = ""
    private let flash: URL
    private var process: Process?
    private var input: Pipe?
    private var quitObserver: NSObjectProtocol?

    init(flash: URL) {
        self.flash = flash
        installed = FileManager.default.fileExists(atPath: flash.path)
    }

    private static var emulator: URL? {
        let local = FirmwareImage.buildRoot.appendingPathComponent("esp-qemu/qemu/bin/qemu-system-xtensa").path
        let paths = [ProcessInfo.processInfo.environment["QEMU_ESP32"],
                     Bundle.main.object(forInfoDictionaryKey: "FisheryQEMU") as? String, local,
                     "/opt/homebrew/bin/qemu-system-xtensa", "/usr/local/bin/qemu-system-xtensa"].compactMap { $0 }
        return paths.first(where: { FileManager.default.isExecutableFile(atPath: $0) })
            .map { URL(fileURLWithPath: $0) }
    }

    func install(_ image: FirmwareImage, offset: Int, application: Bool) async throws {
        guard !running, !installing else { throw FirmwareError("Stop QEMU before installing firmware.") }
        try image.validate(offset: offset, capacity: Self.capacity, application: application)
        if application && !installed &&
            (offset != Self.firstSlot.lowerBound || image.data.count > Self.firstSlot.count) {
            throw FirmwareError("A new virtual ESP32 starts from a full flash image or an app at 0x120000.")
        }
        installing = true
        defer { installing = false }
        let flash = self.flash
        let installed = self.installed
        try await Task.detached(priority: .utility) {
            var bytes: Data
            if !application {
                bytes = Data(repeating: 0xff, count: Self.capacity)
            } else if installed {
                bytes = try Data(contentsOf: flash)
            } else {
                bytes = try Self.template()
            }
            guard bytes.count == Self.capacity else { throw FirmwareError("Expected a 4 MiB virtual flash image.") }
            // Match flash sector erasure when replacing a smaller application.
            let end = offset + image.data.count
            let sectorEnd = (end + 4095) & ~4095
            bytes.replaceSubrange(offset..<end, with: image.data)
            bytes.replaceSubrange(end..<sectorEnd, with: repeatElement(UInt8(0xff), count: sectorEnd - end))
            try bytes.write(to: flash, options: .atomic)
        }.value
        self.installed = true
        append("Installed \(image.name) at \(String(format: "0x%x", offset)).\n")
    }

    private nonisolated static func template() throws -> Data {
        guard let esptool = Serial.esptool(at: FirmwareImage.buildRoot) else {
            throw FirmwareError("Install esptool to prepare virtual flash, or provide a full flash BIN.")
        }
        let firmware = FirmwareImage.buildRoot.appendingPathComponent("firmware-qemu")
        let args = try? String(contentsOf: firmware.appendingPathComponent("flash_args"), encoding: .utf8)
        guard args?.split(whereSeparator: \.isNewline).contains("0x120000 fishery.bin") == true else {
            throw FirmwareError("Build the current qemu profile or provide a full flash BIN.")
        }
        let output = FileManager.default.temporaryDirectory.appendingPathComponent(UUID().uuidString + ".bin")
        defer { try? FileManager.default.removeItem(at: output) }
        let job = Process()
        let pipe = Pipe()
        job.executableURL = URL(fileURLWithPath: esptool)
        job.currentDirectoryURL = firmware
        job.arguments = ["--chip", "esp32", "merge_bin", "--fill-flash-size", "4MB", "-o", output.path, "@flash_args"]
        job.standardOutput = pipe
        job.standardError = pipe
        try job.run()
        let report = pipe.fileHandleForReading.readDataToEndOfFile()
        job.waitUntilExit()
        guard job.terminationStatus == 0 else {
            throw FirmwareError("Could not prepare virtual flash. " + String(decoding: report, as: UTF8.self).suffix(500))
        }
        return try Data(contentsOf: output)
    }

    func start(headless: Bool = false) throws {
        guard installed, !installing, !running else { return }
        guard let emulator = Self.emulator else {
            throw FirmwareError("Install Espressif QEMU or set QEMU_ESP32 to its executable.")
        }
        if !headless {
            let bytes = try Data(contentsOf: flash, options: .mappedIfSafe)
            let hardwareOnly = Data((FirmwareImage.projectRepository
                + "/releases/latest/download/fishery-").utf8)
            if bytes.count >= Self.firstSlot.upperBound,
               bytes[Self.firstSlot].range(of: hardwareOnly) != nil {
                let message = "This Fishery BIN targets the physical display. Choose a virtual BIN from GitHub Releases in Firmware."
                bootIssue = message
                throw FirmwareError(message)
            }
        }
        let monitor = headless ? nil : try QEMUDisplay()
        let job = Process()
        let output = Pipe()
        let input = Pipe()
        job.executableURL = emulator
        job.currentDirectoryURL = flash.deletingLastPathComponent()
        job.arguments = ["-machine", "esp32", "-drive", "file=\(flash.lastPathComponent),if=mtd,format=raw",
                         "-serial", "stdio", "-monitor", "none", "-display", "none"]
        if let monitor {
            job.arguments?.append(contentsOf: ["-qmp", "unix:\(monitor.socketPath),server=on,wait=off"])
        }
        job.standardOutput = output
        job.standardError = output
        job.standardInput = input
        _ = fcntl(input.fileHandleForWriting.fileDescriptor, F_SETNOSIGPIPE, 1)
        output.fileHandleForReading.readabilityHandler = { [weak self] handle in
            let data = handle.availableData
            if data.isEmpty {
                handle.readabilityHandler = nil
            } else {
                let text = String(decoding: data, as: UTF8.self)
                DispatchQueue.main.async {
                    guard let self, self.running else { return }
                    self.serial.receiveGuest(data)
                    self.append(text)
                }
            }
        }
        job.terminationHandler = { [weak self] job in
            DispatchQueue.main.async {
                guard let self, self.process === job else { return }
                self.process = nil
                self.input = nil
                self.serial.guestStopped()
                self.display?.stop()
                self.display = nil
                self.hasDisplay = false
                if let observer = self.quitObserver { NotificationCenter.default.removeObserver(observer) }
                self.quitObserver = nil
                self.running = false
                self.append("\nQEMU exited (\(job.terminationStatus)).\n")
            }
        }
        do {
            screen.frame = nil
            bootIssue = nil
            bootLog = ""
            try job.run()
            self.input = input
            process = job
            display = monitor
            hasDisplay = monitor != nil
            monitor?.start { [weak self, weak job] image in
                DispatchQueue.main.async {
                    guard let self, self.process === job else { return }
                    self.screen.frame = image
                }
            }
            quitObserver = NotificationCenter.default.addObserver(
                forName: NSApplication.willTerminateNotification, object: nil, queue: .main
            ) { [weak job, weak monitor] _ in
                monitor?.stop()
                if job?.isRunning == true { job?.terminate() }
            }
            running = true
        } catch {
            monitor?.stop()
            output.fileHandleForReading.readabilityHandler = nil
            throw error
        }
    }

    func stop() { process?.terminate() }

    func send(_ line: String) {
        guard running, let input, !line.isEmpty else { return }
        do { try input.fileHandleForWriting.write(contentsOf: Data((line + "\r\n").utf8)) }
        catch { append(error.localizedDescription + "\n") }
    }

    private func append(_ text: String) {
        console = String((console + text).suffix(256 * 1024))
        bootLog = String((bootLog + text).suffix(6000))
        if bootLog.contains("READY FISHERY/1") {
            bootIssue = nil
        } else if bootLog.contains("No bootable app partitions") || bootLog.contains("invalid header: 0xffffffff") {
            bootIssue = "QEMU could not find a bootable app. Check the image type and flash address."
        } else if bootLog.contains("abort() was called") || bootLog.contains("Guru Meditation Error") {
            bootIssue = "The firmware crashed in QEMU. See the serial console for the error."
        }
    }

    deinit {
        display?.stop()
        if let quitObserver { NotificationCenter.default.removeObserver(quitObserver) }
        if process?.isRunning == true { process?.terminate() }
    }
}
