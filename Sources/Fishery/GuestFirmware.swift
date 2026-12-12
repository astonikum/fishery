import AppKit
import Darwin
import Foundation

@MainActor
final class GuestFirmware: ObservableObject {
    nonisolated static let capacity = 4 * 1024 * 1024
    nonisolated static let firstSlot = 0x120000..<0x280000

    @Published private(set) var installed: Bool
    @Published private(set) var running = false
    @Published private(set) var installing = false
    lazy var serial = Serial(guestSend: { [weak self] line in
        DispatchQueue.main.async { self?.send(line) }
    })
    var onWindowChange: ((CGRect?) -> Void)?
    private var diagnosticsBuffer = Data()
    private var serialSession = UUID()
    private let flash: URL
    private var process: Process?
    private var restartRequested = false
    private var input: Pipe?
    private var quitObserver: NSObjectProtocol?

    init(flash: URL) {
        self.flash = flash
        installed = FileManager.default.fileExists(atPath: flash.path)
    }

    private static var emulator: URL? {
        let local = FirmwareImage.buildRoot.appendingPathComponent("esp-qemu/qemu/bin/qemu-system-xtensa").path
        let paths = [Bundle.main.url(forAuxiliaryExecutable: "qemu-system-xtensa")?.path,
                     ProcessInfo.processInfo.environment["QEMU_ESP32"],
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
        serial.append("Installed \(image.name) at \(String(format: "0x%x", offset)).")
    }

    private nonisolated static func template() throws -> Data {
        let local = FirmwareImage.buildRoot.appendingPathComponent("firmware-qemu")
        let folder = Bundle.main.url(forResource: "esp32-boot", withExtension: nil) ?? local
        let files = [(0x1000, "bootloader/bootloader.bin", 0x8000),
                     (0x8000, "partition_table/partition-table.bin", 0x9000),
                     (0x3e0000, "ota_data_initial.bin", 0x3e2000)]
        var data = Data(repeating: 0xff, count: capacity)
        for (start, name, limit) in files {
            guard let part = try? Data(contentsOf: folder.appendingPathComponent(name)),
                  !part.isEmpty, part.count <= limit - start else {
                throw FirmwareError("Missing or invalid " + name + ". Build the qemu profile first.")
            }
            data.replaceSubrange(start..<(start + part.count), with: part)
        }
        return data
    }

    func start() throws {
        guard installed, !installing, !running else { return }
        guard let emulator = Self.emulator else {
            throw FirmwareError("Install Espressif QEMU or set QEMU_ESP32 to its executable.")
        }
        let job = Process()
        let output = Pipe()
        let diagnostics = Pipe()
        let input = Pipe()
        let session = UUID()
        job.executableURL = emulator
        job.currentDirectoryURL = flash.deletingLastPathComponent()
        job.arguments = ["-machine", "esp32", "-drive", "file=\(flash.lastPathComponent),if=mtd,format=raw",
                         "-serial", "stdio", "-monitor", "none", "-display", "sdl,show-cursor=on"]
        if let rom = Bundle.main.url(forResource: "qemu", withExtension: nil) {
            job.arguments?.append(contentsOf: ["-L", rom.path])
        }
        job.standardOutput = output
        job.standardError = diagnostics
        job.standardInput = input
        _ = fcntl(input.fileHandleForWriting.fileDescriptor, F_SETNOSIGPIPE, 1)
        output.fileHandleForReading.readabilityHandler = { [weak self] handle in
            let bytes = handle.availableData
            if bytes.isEmpty {
                handle.readabilityHandler = nil
            } else {
                DispatchQueue.main.async {
                    guard let self, self.process != nil, self.serialSession == session else { return }
                    self.serial.receiveGuest(bytes)
                }
            }
        }
        diagnostics.fileHandleForReading.readabilityHandler = { [weak self] handle in
            let bytes = handle.availableData
            if bytes.isEmpty {
                handle.readabilityHandler = nil
            } else {
                DispatchQueue.main.async {
                    guard let self, self.process != nil, self.serialSession == session else { return }
                    self.receiveDiagnostics(bytes)
                }
            }
        }
        job.terminationHandler = { [weak self] job in
            DispatchQueue.main.async {
                guard let self, self.process === job else { return }
                self.process = nil
                self.input = nil
                self.onWindowChange?(nil)
                self.serial.guestStopped()
                if let observer = self.quitObserver { NotificationCenter.default.removeObserver(observer) }
                self.quitObserver = nil
                self.running = false
                self.serial.append("QEMU exited (\(job.terminationStatus)).")
                if self.restartRequested {
                    self.restartRequested = false
                    do { try self.start() }
                    catch { self.serial.append("QEMU restart failed. " + error.localizedDescription) }
                }
            }
        }
        do {
            try job.run()
            self.input = input
            process = job
            diagnosticsBuffer.removeAll()
            serialSession = session
            quitObserver = NotificationCenter.default.addObserver(
                forName: NSApplication.willTerminateNotification, object: nil, queue: .main
            ) { [weak job] _ in
                if job?.isRunning == true { job?.terminate() }
            }
            running = true
            serial.guestStarted()
        } catch {
            output.fileHandleForReading.readabilityHandler = nil
            diagnostics.fileHandleForReading.readabilityHandler = nil
            throw error
        }
    }

    // SDL reports host clicks on stderr. Only the serial port talks to the guest.
    private func receiveDiagnostics(_ bytes: Data) {
        diagnosticsBuffer.append(bytes)
        while let end = diagnosticsBuffer.firstIndex(of: 10) {
            let line = String(decoding: diagnosticsBuffer[..<end], as: UTF8.self)
            diagnosticsBuffer.removeSubrange(...end)
            if line.hasPrefix("FISHERY_WINDOW ") {
                let values = line.split(separator: " ").dropFirst().compactMap { Int($0) }
                if values.count == 4, values[2] > 0, values[3] > 0 {
                    onWindowChange?(CGRect(x: values[0], y: values[1], width: values[2], height: values[3]))
                } else {
                    onWindowChange?(nil)
                }
            } else if let key = ["LEFT", "OK", "RIGHT", "HOLD"].first(where: { line == "FISHERY_BUTTON " + $0 }) {
                serial.sendCommand("KEY " + key)
            } else {
                serial.append("QEMU: " + line)
            }
        }
        if diagnosticsBuffer.count > 8192 {
            serial.append("QEMU: " + String(decoding: diagnosticsBuffer, as: UTF8.self))
            diagnosticsBuffer.removeAll()
        }
    }

    func restart() {
        guard let process else { return }
        restartRequested = true
        if process.isRunning { process.terminate() }
    }

    func stop() {
        restartRequested = false
        if process?.isRunning == true { process?.terminate() }
    }

    private func send(_ line: String) {
        guard running, let input, !line.isEmpty else { return }
        do { try input.fileHandleForWriting.write(contentsOf: Data((line + "\r\n").utf8)) }
        catch { serial.append(error.localizedDescription) }
    }

    deinit {
        if let quitObserver { NotificationCenter.default.removeObserver(quitObserver) }
        if process?.isRunning == true { process?.terminate() }
    }
}
