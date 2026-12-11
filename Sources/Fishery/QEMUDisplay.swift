import AppKit
import Darwin
import ImageIO

// Socket, timer and frame cache are confined to queue.
final class QEMUDisplay: @unchecked Sendable {
    private let queue = DispatchQueue(label: "fishery.qemu.display", qos: .userInitiated)
    let directory: URL
    var socketPath: String { directory.appendingPathComponent("qmp").path }
    private var timer: DispatchSourceTimer?
    private var socket: Int32 = -1
    private var incoming = Data()
    private var lastPicture: Data?

    init() throws {
        // Keep the address shorter than sockaddr_un.sun_path on macOS.
        directory = URL(fileURLWithPath: "/tmp/fq-" + UUID().uuidString, isDirectory: true)
        try FileManager.default.createDirectory(at: directory, withIntermediateDirectories: false,
                                                attributes: [.posixPermissions: 0o700])
    }

    func start(onFrame: @escaping (CGImage) -> Void) {
        queue.async { [weak self] in
            guard let self else { return }
            let timer = DispatchSource.makeTimerSource(queue: self.queue)
            self.timer = timer
            timer.schedule(deadline: .now(), repeating: .milliseconds(33), leeway: .milliseconds(3))
            timer.setEventHandler { [weak self] in self?.tick(onFrame: onFrame) }
            timer.resume()
        }
    }

    func stop() {
        queue.async {
            self.timer?.cancel()
            self.timer = nil
            self.disconnect()
            try? FileManager.default.removeItem(at: self.directory)
        }
    }

    private func tick(onFrame: (CGImage) -> Void) {
        if socket < 0 && !connectMonitor() { return }
        let picture = directory.appendingPathComponent("frame.ppm")
        guard command(["execute": "screendump", "arguments": ["filename": picture.path]]) != nil else {
            disconnect()
            return
        }
        guard let data = try? Data(contentsOf: picture), data != lastPicture,
              let source = CGImageSourceCreateWithData(data as CFData, nil),
              let image = CGImageSourceCreateImageAtIndex(source, 0, nil) else { return }
        lastPicture = data
        onFrame(image)
    }

    private func connectMonitor() -> Bool {
        guard FileManager.default.fileExists(atPath: socketPath) else { return false }
        let fd = Darwin.socket(AF_UNIX, SOCK_STREAM, 0)
        guard fd >= 0 else { return false }
        var address = sockaddr_un()
        address.sun_len = UInt8(MemoryLayout<sockaddr_un>.size)
        address.sun_family = sa_family_t(AF_UNIX)
        let path = socketPath.utf8CString
        let capacity = MemoryLayout.size(ofValue: address.sun_path)
        guard path.count <= capacity else { close(fd); return false }
        withUnsafeMutableBytes(of: &address.sun_path) { dest in
            path.withUnsafeBytes { source in dest.copyBytes(from: source) }
        }
        let connected = withUnsafePointer(to: &address) {
            $0.withMemoryRebound(to: sockaddr.self, capacity: 1) {
                Darwin.connect(fd, $0, socklen_t(MemoryLayout<sockaddr_un>.size))
            }
        }
        guard connected == 0 else { close(fd); return false }
        var deadline = timeval(tv_sec: 1, tv_usec: 0)
        setsockopt(fd, SOL_SOCKET, SO_RCVTIMEO, &deadline, socklen_t(MemoryLayout<timeval>.size))
        setsockopt(fd, SOL_SOCKET, SO_SNDTIMEO, &deadline, socklen_t(MemoryLayout<timeval>.size))
        _ = fcntl(fd, F_SETNOSIGPIPE, 1)
        socket = fd
        guard message()?["QMP"] != nil, command(["execute": "qmp_capabilities"]) != nil else {
            disconnect()
            return false
        }
        return true
    }

    private func command(_ request: [String: Any]) -> [String: Any]? {
        guard var bytes = try? JSONSerialization.data(withJSONObject: request) else { return nil }
        bytes.append(10)
        while !bytes.isEmpty {
            let n = bytes.withUnsafeBytes { Darwin.write(socket, $0.baseAddress, $0.count) }
            guard n > 0 else { return nil }
            bytes.removeFirst(n)
        }
        while let response = message() {
            if response["return"] != nil || response["error"] != nil { return response }
        }
        return nil
    }

    private func message() -> [String: Any]? {
        while incoming.firstIndex(of: 10) == nil {
            var bytes = [UInt8](repeating: 0, count: 4096)
            let n = Darwin.read(socket, &bytes, bytes.count)
            guard n > 0, incoming.count < 65536 else { return nil }
            incoming.append(contentsOf: bytes.prefix(n))
        }
        guard let end = incoming.firstIndex(of: 10) else { return nil }
        let line = Data(incoming[..<end])
        incoming.removeSubrange(...end)
        return (try? JSONSerialization.jsonObject(with: line)) as? [String: Any]
    }

    private func disconnect() {
        if socket >= 0 { close(socket); socket = -1 }
        incoming.removeAll()
    }
}
