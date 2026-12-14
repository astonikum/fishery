import Darwin
import Foundation

// Same UDP broadcast port as the ESP32. Only forward new guest output to
// the network. Incoming datagrams are never rebroadcast by this bridge.
@MainActor
final class AquariumLAN {
    private var socketSource: DispatchSourceRead?
    private var retry = 0.0
    private var receiveWindow = 0.0
    private var received = 0
    private var recent = [Data]()
    private let deliver: (String) -> Void
    private static let digits = Array("0123456789abcdef".utf8)

    init(deliver: @escaping (String) -> Void) {
        self.deliver = deliver
    }

    deinit { socketSource?.cancel() }

    private func openSocket() -> Int32? {
        if let source = socketSource { return Int32(source.handle) }
        let now = ProcessInfo.processInfo.systemUptime
        guard now >= retry else { return nil }
        retry = now + 5
        let fd = socket(AF_INET, SOCK_DGRAM, IPPROTO_UDP)
        guard fd >= 0 else { return nil }
        var yes: Int32 = 1
        var local = sockaddr_in()
        local.sin_len = UInt8(MemoryLayout<sockaddr_in>.size)
        local.sin_family = sa_family_t(AF_INET)
        local.sin_port = UInt16(37921).bigEndian
        let size = socklen_t(local.sin_len)
        guard setsockopt(fd, SOL_SOCKET, SO_BROADCAST, &yes, socklen_t(MemoryLayout<Int32>.size)) == 0,
              fcntl(fd, F_SETFL, O_NONBLOCK) == 0,
              withUnsafePointer(to: &local, { ptr in
                  ptr.withMemoryRebound(to: sockaddr.self, capacity: 1) { bind(fd, $0, size) }
              }) == 0 else {
            close(fd)
            return nil
        }
        let source = DispatchSource.makeReadSource(fileDescriptor: fd, queue: .main)
        source.setEventHandler { [weak self] in self?.receive(fd) }
        source.setCancelHandler { close(fd) }
        socketSource = source
        source.resume()
        return fd
    }

    // Serial validates lowercase hex before calling us.
    func broadcast(_ hex: String) {
        let bytes = Array(hex.utf8)
        guard (144...1024).contains(bytes.count), bytes.count.isMultiple(of: 2),
              let fd = openSocket() else { return }
        func nibble(_ c: UInt8) -> UInt8 { c <= 57 ? c - 48 : c - 87 }
        var packet = Data(capacity: bytes.count / 2)
        for i in stride(from: 0, to: bytes.count, by: 2) {
            packet.append(nibble(bytes[i]) << 4 | nibble(bytes[i+1]))
        }
        var dest = sockaddr_in()
        dest.sin_family = sa_family_t(AF_INET)
        dest.sin_len = UInt8(MemoryLayout<sockaddr_in>.size)
        dest.sin_port = UInt16(37921).bigEndian
        dest.sin_addr.s_addr = INADDR_BROADCAST
        let size = socklen_t(dest.sin_len)
        let sent = packet.withUnsafeBytes { raw in
            withUnsafePointer(to: &dest) { ptr in
                ptr.withMemoryRebound(to: sockaddr.self, capacity: 1) {
                    sendto(fd, raw.baseAddress, raw.count, 0, $0, size)
                }
            }
        }
        if sent > 0 {
            recent.append(packet)
            if recent.count > 32 { recent.removeFirst() }
        }
    }

    private func receive(_ fd: Int32) {
        let now = ProcessInfo.processInfo.systemUptime
        if now >= receiveWindow {
            receiveWindow = now + 1
            received = 0
        }
        var buffer = [UInt8](repeating: 0, count: 513)
        for _ in 0..<8 {
            let n = recv(fd, &buffer, 513, 0)
            if n < 0 { return }
            guard received < 24, (72...512).contains(n), !recent.contains(Data(buffer.prefix(n))) else { continue }
            received += 1
            var hex = [UInt8]()
            hex.reserveCapacity(n*2)
            for b in buffer.prefix(n) {
                hex.append(Self.digits[Int(b >> 4)])
                hex.append(Self.digits[Int(b & 15)])
            }
            deliver(String(decoding: hex, as: UTF8.self))
        }
    }
}
