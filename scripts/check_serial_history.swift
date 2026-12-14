import Foundation
import Combine

@main
struct CheckSerialHistory {
    static func main() {
        let history = SerialHistory()
        var updates = 0
        let observation = history.objectWillChange.sink { updates += 1 }
        history.capture(Data("Привет\n".utf8))
        history.recordSent("key hidden", complete: "sensitive")
        precondition(history.terminalText == "Привет\n› key hidden\n")
        precondition(history.fullTerminalText == "Привет\n› sensitive\n")
        precondition(history.receivedText == "Привет\n")
        history.clearReceived()
        history.capture(Data(0...16))
        precondition(history.receivedHex == "00 01 02 03 04 05 06 07 08 09 0A 0B 0C 0D 0E 0F\n10")
        for i in 0..<4096 {
            history.capture(Data(repeating: 65, count: 128))
            history.append(String(i))
        }
        precondition(history.receivedText == String(repeating: "A", count: 262144))
        precondition(history.terminalText == history.fullTerminalText)
        precondition(history.log.count == 240 && history.log.last == "4095")
        RunLoop.main.run(until: Date().addingTimeInterval(0.2))
        precondition(updates == 2) // One explicit clear and one batched refresh.
        observation.cancel()
        print("History limits, UTF-8, TX masking, hex, and burst updates passed")
    }
}
