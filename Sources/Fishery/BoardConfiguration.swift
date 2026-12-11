import Foundation

/// DeviceConfig v1 from firmware/main/settings.h. GPIO -1 is 0xff.
struct BoardConfiguration: Equatable {
    private var bytes: [UInt8]

    init?(hex: String) {
        let wire = Array(hex.utf8)
        guard wire.count == 38 else { return nil }
        var result: [UInt8] = []
        for i in stride(from: 0, to: wire.count, by: 2) {
            guard let byte = UInt8(String(decoding: wire[i...i + 1], as: UTF8.self), radix: 16) else { return nil }
            result.append(byte)
        }
        guard result[0] == 1, result[2] <= 2 else { return nil }
        bytes = result
    }

    var hex: String { bytes.map { String(format: "%02x", $0) }.joined() }
    var batteryEnabled: Bool {
        get { bytes[1] & 2 != 0 }
        set { bytes[1] = (bytes[1] & ~2) | (newValue ? 2 : 0) }
    }
    var batteryFixed: Bool {
        get { bytes[1] & 4 != 0 }
        set { bytes[1] = (bytes[1] & ~4) | (newValue ? 4 : 0) }
    }
    var panel: Int {
        get { Int(bytes[2]) }
        set { setByte(2, newValue) }
    }
    var batteryPin: Int {
        get { pin(5) }
        set { setPin(5, newValue) }
    }
    var batteryValue: Int {
        get { Int(bytes[6]) }
        set { setByte(6, newValue) }
    }
    var spiMHz: Int {
        get { Int(bytes[7]) }
        set { setByte(7, newValue) }
    }
    var xGap: Int {
        get { Int(bytes[8]) }
        set { setByte(8, newValue) }
    }
    var yGap: Int {
        get { Int(bytes[9]) }
        set { setByte(9, newValue) }
    }

    func displayFlag(_ index: Int) -> Bool { bytes[3] & (1 << index) != 0 }
    mutating func setDisplayFlag(_ index: Int, _ enabled: Bool) {
        let mask: UInt8 = 1 << index
        bytes[3] = (bytes[3] & ~mask) | (enabled ? mask : 0)
    }

    func displayPin(_ index: Int) -> Int { pin(10 + index) }
    mutating func setDisplayPin(_ index: Int, _ value: Int) { setPin(10 + index, value) }

    func buttonPin(_ index: Int) -> Int { pin(16 + index) }
    mutating func setButtonPin(_ index: Int, _ value: Int) { setPin(16 + index, value) }
    func buttonMode(_ index: Int) -> Int { Int(bytes[4] >> (2 * index) & 3) }
    mutating func setButtonMode(_ index: Int, _ value: Int) {
        let shift = 2 * index
        bytes[4] = (bytes[4] & ~(3 << shift)) | (UInt8(clamping: value) & 3) << shift
    }

    private func pin(_ index: Int) -> Int { Int(Int8(bitPattern: bytes[index])) }
    private mutating func setPin(_ index: Int, _ value: Int) { bytes[index] = UInt8(bitPattern: Int8(clamping: value)) }
    private mutating func setByte(_ index: Int, _ value: Int) { bytes[index] = UInt8(clamping: value) }
}

struct BoardConfigurationReport: Equatable {
    let configuration: BoardConfiguration
    let needsRestart: Bool
    let liveBattery, lastBattery: Int?

    init?(line: String) {
        guard line.hasPrefix("CONFIG ") else { return nil }
        let fields = line.split(separator: " ")
        func value(_ key: String) -> String? {
            fields.first { $0.hasPrefix(key) }.map { String($0.dropFirst(key.count)) }
        }
        guard let encoded = value("DATA="), let configuration = BoardConfiguration(hex: encoded) else { return nil }
        self.configuration = configuration
        needsRestart = value("PENDING=") == "1"
        liveBattery = value("LIVE=").flatMap { Int($0) }.flatMap { (0...100).contains($0) ? $0 : nil }
        lastBattery = value("LAST=").flatMap { Int($0) }.flatMap { (0...100).contains($0) ? $0 : nil }
    }
}


struct BoardWiFiNetwork: Equatable {
    let ssid: String
    let password: String

    init?(encodedSSID: Substring, encodedPassword: Substring) {
        guard let ssid = Self.decode(encodedSSID), !ssid.isEmpty,
              let password = encodedPassword == "-" ? "" : Self.decode(encodedPassword) else { return nil }
        self.ssid = ssid
        self.password = password
    }

    private static func decode(_ hex: Substring) -> String? {
        let wire = Array(hex.utf8)
        guard wire.count % 2 == 0 else { return nil }
        var result: [UInt8] = []
        for i in stride(from: 0, to: wire.count, by: 2) {
            guard let byte = UInt8(String(decoding: wire[i...i + 1], as: UTF8.self), radix: 16) else { return nil }
            result.append(byte)
        }
        return String(bytes: result, encoding: .utf8)
    }
}
