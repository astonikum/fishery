import FishCore
import SwiftUI

struct BoardSettingsView: View {
    @ObservedObject var serial: Serial
    let simulated: Bool
    @State private var draft: BoardConfiguration?
    @State private var editingNetwork: Int?
    @State private var ssid = ""
    @State private var password = ""
    @State private var openNetwork = false
    @State private var showPassword = false
    @State private var savingNetwork = false

    private var ready: Bool { serial.connected && serial.supportsSnapshot }
    private var canRequest: Bool { ready && !serial.pending && !serial.flashing }

    var body: some View {
        Group {
            Section("Settings in flash") {
                if let version = serial.deviceReport?.version {
                    LabeledContent("Running firmware", value: version)
                }
                HStack {
                    Button("Read from flash") {
                        draft = nil
                        serial.readBoardSettings()
                    }
                    .disabled(!canRequest)
                    if let report = serial.boardConfiguration {
                        Button("Save to flash") {
                            if let draft { serial.writeBoardSettings(draft, baseline: report.configuration) }
                        }
                        .disabled(!canRequest || draft == nil || draft == report.configuration)
                        if report.needsRestart {
                            Button("Restart device") { serial.restartBoardSettings() }
                                .disabled(!canRequest || (draft != nil && draft != report.configuration))
                        }
                    }
                    if serial.pending { ProgressView().controlSize(.small) }
                }
                if !ready {
                    Text(simulated ? "Start QEMU with Play. Settings require current Fishery firmware."
                                   : "Connect the ESP32 in USB & Flash to edit its settings.")
                        .font(.caption).foregroundStyle(.secondary)
                } else if serial.boardConfiguration?.needsRestart == true {
                    Text("Saved hardware changes take effect after a restart.")
                        .font(.caption).foregroundStyle(.secondary)
                }
                if let error = serial.settingsError {
                    Text(error).font(.caption).foregroundStyle(.red)
                }
            }

            if let report = serial.boardConfiguration {
                let configuration = Binding(
                    get: { draft ?? report.configuration },
                    set: { draft = $0 }
                )
                BoardHardwareFields(configuration: configuration, report: report, simulated: simulated)
                    .disabled(!canRequest)
            }

            if let networks = serial.wifiNetworks {
                wifiSection(networks)
                    .disabled(!canRequest)
            }
        }
        .onAppear {
            if canRequest { serial.readBoardSettings() }
            else { loadIfNeeded() }
        }
        .onChange(of: serial.connected) { _, connected in
            if !connected { draft = nil; clearNetwork() }
            loadIfNeeded()
        }
        .onChange(of: serial.guestProtocolReady) { _, _ in loadIfNeeded() }
        .onChange(of: serial.pending) { _, pending in
            if !pending && savingNetwork {
                savingNetwork = false
                if serial.settingsError == nil { clearNetwork() }
            }
            loadIfNeeded()
        }
        .onChange(of: serial.boardConfiguration?.configuration) { _, current in
            if current == nil || current == draft { draft = nil }
        }
    }

    private func loadIfNeeded() {
        if canRequest, serial.boardConfiguration == nil, serial.settingsError == nil {
            serial.readBoardSettings()
        }
    }

    private func wifiSection(_ networks: [BoardWiFiNetwork]) -> some View {
        Section("Wi-Fi") {
            if networks.isEmpty {
                Text("No saved networks").foregroundStyle(.secondary)
            }
            ForEach(networks.indices, id: \.self) { index in
                let network = networks[index]
                HStack {
                    Text("\(index + 1). \(network.ssid)")
                    if network.password.isEmpty {
                        Text("Open").font(.caption).foregroundStyle(.secondary)
                    }
                    Spacer()
                    Button("Edit", systemImage: "square.and.pencil") {
                        editingNetwork = index + 1
                        ssid = network.ssid
                        password = network.password
                        openNetwork = network.password.isEmpty
                        showPassword = false
                    }
                    .labelStyle(.iconOnly)
                    Button("Move up", systemImage: "arrow.up") {
                        clearNetwork()
                        serial.moveNetwork(from: index + 1, to: index)
                    }
                    .labelStyle(.iconOnly)
                    .disabled(index == 0)
                    Button("Remove network", systemImage: "trash", role: .destructive) {
                        clearNetwork()
                        serial.removeNetwork(at: index + 1)
                    }
                    .labelStyle(.iconOnly)
                }
                .buttonStyle(.borderless)
            }

            if editingNetwork != nil || networks.count < 4 {
                TextField("Network name", text: $ssid)
                Toggle("Open network", isOn: $openNetwork)
                if !openNetwork {
                    HStack {
                        if showPassword {
                            TextField("Password", text: $password)
                        } else {
                            SecureField("Password", text: $password)
                        }
                        Button(showPassword ? "Hide password" : "Show password",
                               systemImage: showPassword ? "eye.slash" : "eye") { showPassword.toggle() }
                            .labelStyle(.iconOnly)
                    }
                }
                HStack {
                    Button(editingNetwork == nil ? "Add network" : "Save network") {
                        savingNetwork = true
                        serial.saveNetwork(ssid: ssid, password: openNetwork ? "" : password,
                                           replacing: editingNetwork)
                    }
                    .disabled(!validNetwork)
                    if editingNetwork != nil {
                        Button("Cancel", role: .cancel, action: clearNetwork)
                    }
                }
            }
            Text("Networks are tried from top to bottom. Wi-Fi edits are saved immediately.")
                .font(.caption).foregroundStyle(.secondary)
        }
    }

    private var validNetwork: Bool {
        !ssid.isEmpty && ssid.utf8.count <= 32 && !ssid.contains("|") &&
        ssid.utf8.allSatisfy { $0 >= 32 && $0 != 127 } &&
        (openNetwork || ((8...63).contains(password.utf8.count) &&
                         password.utf8.allSatisfy { $0 >= 32 && $0 != 127 }))
    }

    private func clearNetwork() {
        editingNetwork = nil
        ssid = ""
        password = ""
        openNetwork = false
        showPassword = false
    }
}

private struct BoardHardwareFields: View {
    @Binding var configuration: BoardConfiguration
    let report: BoardConfigurationReport
    let simulated: Bool

    private let lcdPins = ["SPI clock", "SPI MOSI", "Chip select (CS)", "Data/command", "Reset", "Backlight"]
    private let screenFlags = ["Swap axes", "Mirror X", "Mirror Y", "Invert colors", "BGR color order", "Active-low backlight"]
    private let buttons = ["Left", "OK", "Right"]

    var body: some View {
        Section("Battery") {
            Toggle("Enabled", isOn: $configuration.batteryEnabled)
            if let live = report.liveBattery {
                LabeledContent("Current value", value: "\(live)%")
            }
            if let last = report.lastBattery, !configuration.batteryFixed {
                LabeledContent("Last saved reading", value: "\(last)%")
            }
            Picker("Reading mode", selection: $configuration.batteryFixed) {
                Text("ADC1").tag(false)
                Text("Fixed percentage").tag(true)
            }
            if !configuration.batteryFixed {
                Picker("ADC1 pin", selection: $configuration.batteryPin) {
                    Text("Unassigned").tag(-1)
                    ForEach(32...39, id: \.self) { Text("GPIO \($0)").tag($0) }
                }
            }
            if configuration.batteryFixed || simulated {
                Stepper(value: $configuration.batteryValue, in: 0...100) {
                    LabeledContent(simulated ? "Simulated value" : "Fixed value", value: "\(configuration.batteryValue)%")
                }
            }
        }

        Section("Screen in flash") {
            Picker("Model", selection: $configuration.panel) {
                ForEach(0..<Int(fish_panel_count()), id: \.self) { Text(Device.label($0)).tag($0) }
            }
            numeric("X offset", $configuration.xGap)
            numeric("Y offset", $configuration.yGap)
            ForEach(screenFlags.indices, id: \.self) { index in
                Toggle(screenFlags[index], isOn: Binding(
                    get: { configuration.displayFlag(index) },
                    set: { configuration.setDisplayFlag(index, $0) }
                ))
            }
            numeric("SPI clock (MHz)", $configuration.spiMHz)
            ForEach(lcdPins.indices, id: \.self) { index in
                numeric(lcdPins[index], Binding(get: { configuration.displayPin(index) },
                                                 set: { configuration.setDisplayPin(index, $0) }))
            }
            Text(simulated ? "GPIO values are stored in QEMU flash and are used on physical boards."
                           : "Use −1 to disable CS, reset, or backlight if your wiring does not use it.")
                .font(.caption).foregroundStyle(.secondary)
        }

        Section("Buttons") {
            ForEach(buttons.indices, id: \.self) { index in
                numeric("\(buttons[index]) GPIO", Binding(get: { configuration.buttonPin(index) },
                                                            set: { configuration.setButtonPin(index, $0) }))
                Picker("\(buttons[index]) input", selection: Binding(
                    get: { configuration.buttonMode(index) },
                    set: { configuration.setButtonMode(index, $0) }
                )) {
                    Text("Active-low · pull-up").tag(0)
                    Text("Active-high · pull-down").tag(1)
                    Text("Active-low · external bias").tag(2)
                    Text("Active-high · external bias").tag(3)
                }
            }
            Text("Use −1 to disable a button.").font(.caption).foregroundStyle(.secondary)
        }
    }

    private func numeric(_ title: String, _ value: Binding<Int>) -> some View {
        LabeledContent(title) {
            TextField(title, value: value, format: .number.grouping(.never))
                .labelsHidden()
                .multilineTextAlignment(.trailing)
                .monospacedDigit()
                .frame(width: 72)
        }
    }
}
