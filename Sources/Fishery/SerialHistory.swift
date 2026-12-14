import Foundation
import Combine

// UART parsing and peer forwarding stay synchronous. Only the visible
// console subscribes to redraws, regardless of how many tanks are connected.
final class SerialHistory: ObservableObject {
    let objectWillChange = ObservableObjectPublisher()
    private static let capacity = 256 * 1024
    private var scheduled = false
    private(set) var log: [String] = []
    private var receivedBytes = Data()
    private var terminalBytes = Data()
    private var fullTerminalBytes = Data()
    var fullTerminalText: String { String(decoding: fullTerminalBytes, as: UTF8.self) }
    var receivedText: String { String(decoding: receivedBytes, as: UTF8.self) }
    var terminalText: String { String(decoding: terminalBytes, as: UTF8.self) }

    var receivedHex: String {
        let digits = Array("0123456789ABCDEF".utf8)
        var output = [UInt8]()
        output.reserveCapacity(receivedBytes.count * 3)
        for (index, byte) in receivedBytes.enumerated() {
            if index != 0 { output.append(index % 16 == 0 ? 10 : 32) }
            output.append(digits[Int(byte >> 4)])
            output.append(digits[Int(byte & 15)])
        }
        return String(decoding: output, as: UTF8.self)
    }

    private func invalidate() {
        guard !scheduled else { return }
        scheduled = true
        DispatchQueue.main.asyncAfter(deadline: .now() + .milliseconds(80)) { [weak self] in
            self?.scheduled = false
            self?.objectWillChange.send()
        }
    }

    func clearReceived() {
        receivedBytes.removeAll(keepingCapacity: true)
        terminalBytes.removeAll(keepingCapacity: true)
        fullTerminalBytes.removeAll(keepingCapacity: true)
        objectWillChange.send()
    }

    private static func write(_ bytes: Data, to buffer: inout Data) {
        buffer.append(bytes)
        if buffer.count > capacity { buffer.removeFirst(buffer.count - capacity) }
    }

    func capture(_ bytes: Data) {
        Self.write(bytes, to: &receivedBytes)
        Self.write(bytes, to: &terminalBytes)
        Self.write(bytes, to: &fullTerminalBytes)
        invalidate()
    }

    func recordSent(_ redacted: String, complete: String) {
        let prefix = terminalBytes.isEmpty || terminalBytes.last == 10 ? "› " : "\n› "
        let bytes = Data((prefix + redacted + "\n").utf8)
        Self.write(bytes, to: &terminalBytes)
        Self.write(redacted == complete ? bytes : Data((prefix + complete + "\n").utf8), to: &fullTerminalBytes)
        invalidate()
    }

    func append(_ line: String) {
        log.append(line)
        if log.count > 240 { log.removeFirst(log.count - 240) }
        invalidate()
    }
}
