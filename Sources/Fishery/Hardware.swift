import FishCore
import SwiftUI

struct DeviceFlashView: View {
    let device: Device
    let serial: Serial
    @ObservedObject var guest: GuestFirmware

    var body: some View {
        let qemu = device.type == .virtual
        Hardware(device: device, serial: qemu ? guest.serial : serial, qemu: qemu).id(qemu)
    }
}

struct Hardware: View {
    let device: Device
    @ObservedObject var serial: Serial
    var qemu = false
    @State private var ports = Serial.ports()
    @State private var writing = false
    @State private var command = ""
    private enum ConsoleMode: Hashable { case terminal, raw, hex, activity }
    @State private var consoleMode = ConsoleMode.terminal
    @State private var findRequest = 0
    @State private var showSensitive = false
    @State private var selected: String?

    private var draft: String { serial.draft.trimmingCharacters(in: .whitespacesAndNewlines) }
    private var validDraft: Bool { Collection.decode(draft) != nil }

    var body: some View {
        VStack(spacing: 0) {
            if device.type == .physical {
                connectionBar
                Divider()
            }
            HSplitView {
                VSplitView {
                    flashReader
                    console
                }
                .frame(minWidth: 305, idealWidth: 430)

                TabView {
                    collectionEditor.tabItem { Label("Fish", systemImage: "fish") }
                    decorEditor.tabItem { Label("Decor", systemImage: "leaf") }
                }
                .frame(minWidth: 290, idealWidth: 440)
            }
        }
        .onAppear {
            if device.type == .virtual && !qemu && (serial.draft.isEmpty || serial.draft == serial.snapshot) {
                if serial.info.isEmpty { serial.sendCommand("INFO") }
                serial.readSnapshot()
            }
            if device.type == .virtual && !qemu { serial.sendCommand("DEVICE") }
        }
        .confirmationDialog("Write the collection to flash?", isPresented: $writing, titleVisibility: .visible) {
            Button("Write", role: .destructive) { serial.writeSnapshot(draft) }
        } message: { Text(device.displayName) }
    }

    private var connectionBar: some View {
        HStack {
            Picker("Port", selection: $serial.path) {
                Text("Select a USB port").tag("")
                ForEach(ports, id: \.self) { Text($0).tag($0) }
            }
            .disabled(serial.connected || serial.flashing)
            Button {
                ports = Serial.ports()
                if !ports.contains(serial.path) { serial.path = "" }
            } label: { Label("Refresh ports", systemImage: "arrow.clockwise") }
            .labelStyle(.iconOnly)
            .disabled(serial.connected || serial.flashing)
            Picker("Baud", selection: $serial.baudRate) {
                ForEach([9600, 19200, 38400, 57600, 74880, 115200, 230400, 460800, 921600], id: \.self) {
                    Text(String($0)).tag($0)
                }
            }
            .disabled(serial.connected || serial.flashing)
            Button(serial.connected ? "Disconnect" : "Connect") {
                if serial.connected { serial.disconnect() } else { serial.connect(serial.path) }
            }
            .disabled(serial.path.isEmpty || serial.flashing)
            if serial.flashing { ProgressView().controlSize(.small) }
        }
        .padding(12)
    }

    private var flashReader: some View {
        VStack(alignment: .leading, spacing: 9) {
            HStack {
                Label(qemu ? "QEMU Flash Memory" : "Flash Memory", systemImage: "externaldrive").font(.headline)
                Spacer()
                Text("FISH1").font(.caption.monospaced()).foregroundStyle(.secondary)
            }
            if qemu && !serial.connected {
                Text("Start QEMU with Play in the sidebar.").font(.caption).foregroundStyle(.secondary)
            } else if qemu && !serial.supportsSnapshot {
                Text("The serial console is connected. Flash editing requires Fishery firmware.")
                    .font(.caption).foregroundStyle(.secondary)
            }
            if let report = serial.deviceReport {
                let storage = report.used >= 0 && report.free >= 0
                    ? "Flash  \(report.used) B used · \(report.free) B available" : "Flash status unavailable"
                Text("FW \(report.version) · \(storage)")
                    .font(.caption.monospaced()).textSelection(.enabled)
                if report.uuid != "-" {
                    Text("UUID \(report.uuid)").font(.caption.monospaced()).textSelection(.enabled)
                }
            }
            TextEditor(text: $serial.draft)
                .font(.system(.caption, design: .monospaced))
                .scrollContentBackground(.hidden)
                .padding(6)
                .background(.black.opacity(0.10), in: RoundedRectangle(cornerRadius: 6))
                .accessibilityLabel("Flash snapshot")
            HStack {
                Button("Read") { serial.readSnapshot() }
                    .disabled(!serial.connected || !serial.supportsSnapshot || serial.pending)
                    .help("Load the saved collection into the editor")
                Button("Write…") { writing = true }
                    .disabled(!serial.connected || serial.pending || serial.snapshot == nil ||
                              !validDraft || draft == serial.snapshot)
                Spacer()
                if !draft.isEmpty && !validDraft {
                    Text("Invalid snapshot").foregroundStyle(.red)
                } else if validDraft {
                    Text(draft == serial.snapshot ? "Saved" : "Unsaved changes")
                        .foregroundStyle(.secondary)
                }
            }
            .font(.caption)
        }
        .padding(14)
        .frame(minHeight: 160, idealHeight: 230)
    }

    private struct Output: View {
        @ObservedObject var history: SerialHistory
        let mode: ConsoleMode
        let sensitive: Bool
        let findRequest: Int

        var body: some View {
            let text = switch mode {
            case .terminal: sensitive ? history.fullTerminalText : history.terminalText
            case .raw: history.receivedText
            case .hex: history.receivedHex
            case .activity: history.log.joined(separator: "\n")
            }
            SerialConsoleText(text: text, findRequest: findRequest)
        }
    }

    private var console: some View {
        VStack(alignment: .leading, spacing: 9) {
            HStack {
                Label(qemu ? "QEMU Serial" : device.type == .virtual ? "Simulated Serial" : "Serial Console", systemImage: "terminal")
                    .font(.headline)
                Spacer()
                Picker("Serial output", selection: $consoleMode) {
                    Text("Terminal").tag(ConsoleMode.terminal)
                    Text("Raw RX").tag(ConsoleMode.raw)
                    Text("Hex RX").tag(ConsoleMode.hex)
                    Text("Activity").tag(ConsoleMode.activity)
                }
                .labelsHidden()
                .pickerStyle(.segmented)
                .fixedSize()
                Button("Find", systemImage: "magnifyingglass") { findRequest += 1 }
                    .labelStyle(.iconOnly)
                if consoleMode != .activity {
                    Button("Clear", systemImage: "trash") { serial.history.clearReceived() }
                        .labelStyle(.iconOnly)
                }
                if consoleMode == .terminal {
                    Button(showSensitive ? "Hide sensitive TX" : "Show sensitive TX",
                           systemImage: showSensitive ? "eye.slash" : "eye") { showSensitive.toggle() }
                        .labelStyle(.iconOnly)
                        .help(showSensitive ? "Hide passwords and peer keys in outgoing commands."
                                            : "Show outgoing passwords and peer keys in this console.")
                }
            }
            Output(history: serial.history, mode: consoleMode, sensitive: showSensitive, findRequest: findRequest)
            HStack {
                TextField("Command, e.g. HELP", text: $command)
                    .font(.system(.caption, design: .monospaced))
                    .onSubmit(send)
                Button(action: send) {
                    Label("Send command", systemImage: "arrow.up")
                }
                .labelStyle(.iconOnly)
                .disabled(command.trimmingCharacters(in: .whitespacesAndNewlines).isEmpty)
            }
            .disabled(!serial.connected || serial.pending)
        }
        .padding(14)
        .frame(minHeight: 175, idealHeight: 275)
    }

    @ViewBuilder private var decorEditor: some View {
        if let tank = Collection.decode(draft) {
            let names = ["Ribbon kelp", "Golden kelp", "Blue kelp", "Treasure chest",
                         "Skull", "Rocks", "Coral", "Pearl shell", "Tall kelp",
                         "Crystal", "Amber", "Ammonite"]
            List(0..<Int(DECOR_KINDS), id: \.self) { index in
                decorRow(tank, Int32(index), names[index])
            }
        } else {
            ContentUnavailableView("No snapshot", systemImage: "leaf")
        }
    }

    private func decorRow(_ tank: Tank, _ kind: Int32, _ name: String) -> some View {
        var state = tank
        let placed = decor_placed(&state, kind)
        let total = decor_total(&state, kind)
        return HStack {
            TimelineView(.animation(minimumInterval: 1.0 / 15)) { _ in
                let seconds = ProcessInfo.processInfo.systemUptime
                Canvas { context, rect in
                    var pixels = [UInt16](repeating: 0, count: 32 * 32)
                    let w: Int32 = kind == DECOR_TALL_KELP ? 12 : 28
                    decor_draw(kind, 32, 0, 32, (32 - w) / 2, 30, w, 28, seconds, &pixels)
                    if let image = Display.image(pixels, width: 32, height: 32) {
                        context.draw(Image(decorative: image, scale: 1).interpolation(.none).resizable(),
                                     in: CGRect(origin: .zero, size: rect))
                    }
                }
            }
            .frame(width: 36, height: 36)
            .accessibilityHidden(true)
            VStack(alignment: .leading) {
                Text(name)
                Text("\(total - placed) free · \(placed) placed").font(.caption).foregroundStyle(.secondary)
            }
            Spacer()
            Stepper("×\(total)", value: Binding(get: { total }, set: { value in
                guard var next = Collection.decode(draft), decor_set_total(&next, kind, value) else { return }
                serial.draft = Collection.encode(next)
            }), in: placed...Int32(DECOR_LIMIT)).fixedSize()
            Button {
                guard var next = Collection.decode(draft) else { return }
                decor_clear(&next, kind)
                serial.draft = Collection.encode(next)
            } label: { Image(systemName: "arrow.uturn.backward") }
            .help("Return all placed copies to the collection")
            .disabled(placed == 0)
        }.padding(.vertical, 4)
    }

    private var collectionEditor: some View {
        let entries = Collection.entries(draft)
        let active = entries.first(where: { $0.id == selected })
        return VStack(spacing: 0) {
            HStack {
                Label("Fish Collection", systemImage: "fish").font(.headline)
                Text("\(entries.count)/\(FISH_MAX)")
                    .font(.caption.monospacedDigit()).foregroundStyle(.secondary)
                Spacer()
                Menu {
                    Button("Random fish") {
                        add(Collection.addingFish(to: draft), existing: entries.count)
                    }
                    Button("Species sampler") {
                        add(Collection.addingShowcase(to: draft), existing: entries.count)
                    }
                } label: { Label("Add fish", systemImage: "plus") }
                .labelStyle(.iconOnly)
                .disabled(!validDraft || entries.count >= Int(FISH_MAX))
            }
            .padding(14)
            Divider()
            if !entries.isEmpty {
                List(entries, selection: $selected) { entry in
                    HStack(spacing: 10) {
                        FishThumbnail(record: entry.record).frame(width: 72, height: 36)
                        VStack(alignment: .leading, spacing: 3) {
                            Text(entry.name).lineLimit(1)
                            Text(entry.designName)
                                .font(.caption).foregroundStyle(.secondary)
                        }
                        Spacer()
                        if entry.favorite {
                            Image(systemName: "star.fill").foregroundStyle(.yellow)
                                .accessibilityLabel("Favorite")
                        }
                    }
                    .padding(.vertical, 3)
                    .tag(entry.id)
                }
                .listStyle(.inset)
            } else {
                ContentUnavailableView(validDraft ? "Collection is empty" : "No snapshot", systemImage: "fish")
            }

            if let active {
                Divider()
                FishEditor(entry: active) { replacement in
                    let next = Collection.replacing(draft, entry: active, with: replacement)
                    guard Collection.decode(next) != nil else { return false }
                    serial.draft = next
                    selected = replacement.map { String($0.dropLast()) }
                        ?? Collection.entries(next).first?.id
                    return true
                }
                .id(active.record)
                .padding(14)
            }
        }
        .onChange(of: entries.map(\.id), initial: true) { _, ids in
            if !ids.contains(selected ?? "") { selected = ids.first }
        }
    }

    private func add(_ snapshot: String, existing: Int) {
        let updated = Collection.entries(snapshot)
        guard existing < updated.count else { return }
        serial.draft = snapshot
        selected = updated[existing].id
    }

    private func send() {
        guard serial.connected, !serial.pending else { return }
        serial.sendCommand(command)
        command = ""
    }
}

private struct FishThumbnail: View {
    var record: String
    var animated = false

    @ViewBuilder
    var body: some View {
        if animated {
            TimelineView(.animation(minimumInterval: 1.0 / 24)) { _ in
                frame(at: ProcessInfo.processInfo.systemUptime)
            }
        } else {
            frame(at: nil)
        }
    }

    private func frame(at seconds: Double?) -> some View {
        let width: Int32 = 80
        let height: Int32 = animated ? 56 : 48
        var tank = Collection.decode("FISH1" + record) ?? Tank()
        var pixels = [UInt16](repeating: 0, count: Int(width * height))
        if let seconds {
            fish_thumbnail_frame(&tank, width, height, seconds, &pixels)
        } else {
            fish_thumbnail(&tank, width, height, &pixels)
        }
        let image = Display.image(pixels, width: Int(width), height: Int(height))
        return ZStack {
            Color.black
            if let image {
                Image(decorative: image, scale: 1).interpolation(.none).resizable().scaledToFit()
            }
        }
        .clipShape(RoundedRectangle(cornerRadius: 5))
        .accessibilityHidden(true)
    }
}

private struct FishEditor: View {
    let entry: Entry
    let apply: (String?) -> Bool
    @State private var genome: [Int] = []
    @State private var favorite = false
    @State private var duplicate = false

    var body: some View {
        VStack(alignment: .leading, spacing: 9) {
            if !genome.isEmpty {
                let record = Collection.record(genome: genome, favorite: favorite)
                HStack(spacing: 10) {
                    FishThumbnail(record: record, animated: true).frame(width: 88, height: 48)
                    VStack(alignment: .leading, spacing: 4) {
                        Text(entry.name).font(.headline).lineLimit(1)
                        Text(String(entry.id.suffix(8))).font(.caption.monospaced())
                            .foregroundStyle(.secondary)
                    }
                    Spacer()
                    Button {
                        let juvenile = genome[5] & 128
                        genome.replaceSubrange(0...5, with: Collection.randomFish().genome[0...5])
                        genome[5] |= juvenile
                        duplicate = false
                    } label: {
                        Label("Randomize design", systemImage: "dice")
                    }
                    .labelStyle(.iconOnly)
                    .help("Generate a new design while keeping the name, favorite status, and swim path")
                    Toggle("Favorite", systemImage: "star", isOn: $favorite)
                        .toggleStyle(.button).labelStyle(.iconOnly)
                }
                let version = Int32(genome[0])
                Picker(version == 1 ? "Shape" : "Species", selection: $genome[1]) {
                    ForEach(0..<Int(fish_design_count(version)), id: \.self) {
                        Text(String(cString: fish_design_name(version, Int32($0)))).tag($0)
                    }
                }
                HStack {
                    Stepper("Length \(genome[2])", value: $genome[2], in: 18...64)
                    Stepper("Height \(genome[3])", value: $genome[3], in: 6...28)
                }
                if version == 1 {
                    HStack {
                        color("Body", index: 4)
                        color("Tail", index: 5)
                    }
                } else {
                    HStack {
                        Picker("Palette", selection: $genome[4]) {
                            ForEach(0..<Int(FISH_COLORWAY_COUNT), id: \.self) { i in
                                let finish = String(cString: fish_colorway_name(Int32(i)))
                                let title = finish.isEmpty ? "Palette \(i + 1)" : finish
                                HStack(spacing: 4) {
                                    ForEach(0..<3, id: \.self) { channel in
                                        let value = fish_colorway_color(Int32(genome[1]), Int32(i), Int32(channel))
                                        Circle().fill(swatch(value)).frame(width: 9, height: 9)
                                    }
                                    Text(title)
                                }
                                .accessibilityLabel(title)
                                .tag(i)
                            }
                        }
                        Stepper("Variant \((genome[5] & 63) + 1)", value: Binding(
                            get: { genome[5] & 63 }, set: { genome[5] = (genome[5] & 128) | $0 }), in: 0...(Int(FISH_VARIANT_COUNT) - 1))
                    }
                }
                HStack {
                    Button(role: .destructive) { _ = apply(nil) } label: {
                        Label("Remove from snapshot", systemImage: "trash")
                    }
                    .labelStyle(.iconOnly)
                    if duplicate { Text("This fish already exists").font(.caption).foregroundStyle(.red) }
                    Spacer()
                    Button("Apply to snapshot") { duplicate = !apply(record) }
                        .disabled(record == entry.record)
                }
            }
        }
        .onAppear {
            genome = entry.genome
            favorite = entry.favorite
        }
    }

    private func swatch(_ value: UInt16) -> Color {
        Color(red: Double(value >> 11) / 31,
              green: Double((value >> 5) & 63) / 63,
              blue: Double(value & 31) / 31)
    }

    private func color(_ title: String, index: Int) -> some View {
        Picker(title, selection: $genome[index]) {
            ForEach(0..<12, id: \.self) { i in
                let color = fish_palette_color(Int32(i))
                let name = String(format: "#%04X", color)
                Label {
                    Text(name)
                } icon: {
                    Image(systemName: "circle.fill")
                        .foregroundStyle(swatch(color))
                }
                .tag(i)
            }
        }
    }
}
