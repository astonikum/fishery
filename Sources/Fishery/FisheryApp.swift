import FishCore
import SwiftUI

@main
struct FisheryApp: App {
    @StateObject private var workspace = Workspace()

    var body: some Scene {
        WindowGroup("Fishery") {
            Manager(workspace: workspace)
                .frame(minWidth: 850, minHeight: 610)
        }
        .defaultSize(width: 1120, height: 750)

        WindowGroup("Aquarium", id: "physical-preview", for: UUID.self) { $id in
            if let device = workspace.devices.first(where: { $0.id == id }) {
                if device.type == .physical {
                    Aquarium(workspace: workspace, device: device, serial: workspace.serial(for: device))
                        .navigationTitle(device.displayName)
                }
            }
        }
        .windowResizability(.contentSize)
    }
}

struct Manager: View {
    @ObservedObject var workspace: Workspace
    @Environment(\.openWindow) private var openWindow
    @State private var selected: UUID?
    @State private var tab = "Settings"
    @State private var renameTarget: Device?
    @State private var newName = ""
    @State private var removalTarget: Device?

    var body: some View {
        NavigationSplitView {
            List(selection: $selected) {
                ForEach(DeviceKind.allCases, id: \.self) { kind in
                    Section(kind.title) {
                        ForEach(workspace.devices.filter { $0.type == kind }) { device in
                            HStack {
                                Label(device.displayName, systemImage: kind.icon)
                                    .lineLimit(1)
                                Spacer(minLength: 4)
                                if device.type == .virtual {
                                    GuestPlayButton(guest: workspace.guest(for: device)) { play(device) }
                                }
                            }
                            .contextMenu { deviceActions(device) }
                            .tag(device.id)
                        }
                    }
                }
            }
            .navigationSplitViewColumnWidth(min: 155, ideal: 198)
            .toolbar {
                Menu {
                    Button("Virtual aquarium") { add(.virtual) }
                    Button("Physical aquarium") { add(.physical) }
                } label: { Label("Add device", systemImage: "plus") }
                .help("Add device")
            }
        } detail: {
            if let device = workspace.devices.first(where: { $0.id == selected }) {
                VStack(spacing: 0) {
                    Picker("Section", selection: $tab) {
                        ForEach(["Settings", "USB & Flash", "Firmware"], id: \.self) { Text($0) }
                    }
                    .pickerStyle(.segmented)
                    .labelsHidden()
                    .frame(maxWidth: 460)
                    .padding(14)
                    Divider()
                    if tab == "Settings" {
                        DeviceSettings(device: device, serial: workspace.serial(for: device),
                                       guest: workspace.guest(for: device)).id(device.id)
                    } else if tab == "Firmware" {
                        FirmwareView(device: device, serial: workspace.serial(for: device),
                                     guest: workspace.guest(for: device)).id(device.id)
                    } else {
                        DeviceFlashView(device: device, serial: workspace.serial(for: device),
                                        guest: workspace.guest(for: device)).id(device.id)
                    }
                }
                .navigationTitle(device.displayName)
            } else {
                ContentUnavailableView("Select a device", systemImage: "display")
            }
        }
        .onAppear { if selected == nil { selected = workspace.devices.first?.id } }
        .alert("Rename device", isPresented: Binding(
            get: { renameTarget != nil },
            set: { if !$0 { renameTarget = nil } }
        ), presenting: renameTarget) { device in
            TextField("Local name", text: $newName)
            Button("Rename") { commitRename(device.id) }
                .disabled(newName.trimmingCharacters(in: .whitespacesAndNewlines).isEmpty)
            Button("Cancel", role: .cancel) {}
        } message: { _ in Text("This name is used in Fishery.") }
        .confirmationDialog("Remove device from Fishery?", isPresented: Binding(
            get: { removalTarget != nil },
            set: { if !$0 { removalTarget = nil } }
        ), titleVisibility: .visible, presenting: removalTarget) { device in
            Button("Remove", role: .destructive) { removeDevice(device.id) }
            Button("Cancel", role: .cancel) {}
        } message: { device in
            Text(device.type == .virtual
                 ? "\(device.displayName) will be removed from the sidebar. Its local flash files will be kept."
                 : "\(device.displayName) will be removed from the sidebar. Data on the ESP32 will be kept.")
        }
        .alert("Fishery", isPresented: Binding(
            get: { workspace.error != nil },
            set: { if !$0 { workspace.error = nil } }
        )) {
            Button("Close", role: .cancel) {}
        } message: { Text(workspace.error ?? "") }
    }

    @ViewBuilder private func deviceActions(_ device: Device) -> some View {
        Button("Rename…", systemImage: "pencil") {
            newName = device.displayName
            renameTarget = device
        }
        Menu("Upload profile") {
            let count = device.type == .virtual ? Device.displays.count : Int(fish_panel_count())
            ForEach(0..<count, id: \.self) { panel in
                Button {
                    if var current = workspace.devices.first(where: { $0.id == device.id }) {
                        current.panel = panel
                        workspace.update(current)
                    }
                } label: {
                    if panel == device.panel { Label(Device.label(panel), systemImage: "checkmark") }
                    else { Text(Device.label(panel)) }
                }
            }
        }
        Divider()
        Button("Open USB & Flash", systemImage: "cable.connector") {
            selected = device.id
            tab = "USB & Flash"
        }
        if device.type == .virtual {
            let guest = workspace.guest(for: device)
            Button(guest.running ? "Stop QEMU" : "Start QEMU",
                   systemImage: guest.running ? "stop.fill" : "play.fill") { play(device) }
                .disabled(guest.installing)
            if guest.running {
                Button("Restart QEMU", systemImage: "arrow.clockwise") {
                    selected = device.id
                    tab = "USB & Flash"
                    guest.restart()
                }
            }
        } else {
            Button("Open aquarium preview") { openWindow(id: "physical-preview", value: device.id) }
        }
        Divider()
        Button("Remove device…", systemImage: "trash", role: .destructive) {
            removalTarget = device
        }
    }

    private func commitRename(_ id: UUID) {
        let cleaned = newName.trimmingCharacters(in: .whitespacesAndNewlines)
        guard !cleaned.isEmpty,
              var current = workspace.devices.first(where: { $0.id == id }),
              cleaned != current.displayName else { return }
        current.name = cleaned
        workspace.update(current)
    }

    private func removeDevice(_ id: UUID) {
        guard workspace.remove(id) else { return }
        if selected == id {
            selected = workspace.devices.first?.id
            tab = "Settings"
        }
    }

    private func play(_ device: Device) {
        let guest = workspace.guest(for: device)
        selected = device.id
        guard guest.installed else {
            tab = "Firmware"
            workspace.error = "Upload a virtual BIN before starting QEMU."
            return
        }
        tab = "USB & Flash"
        if guest.running {
            guest.stop()
        } else {
            do {
                try guest.start()
            } catch { workspace.error = error.localizedDescription }
        }
    }

    private func add(_ kind: DeviceKind) {
        let count = workspace.devices.filter { $0.type == kind }.count + 1
        let name = kind == .virtual ? "Aquarium \(count)" : "ESP32 \(count)"
        if let id = workspace.add(name: name, kind: kind) {
            selected = id
            tab = "Settings"
        }
    }
}

struct DeviceSettings: View {
    let device: Device
    let serial: Serial
    @ObservedObject var guest: GuestFirmware

    var body: some View {
        Form {
            BoardSettingsView(serial: device.type == .virtual ? guest.serial : serial,
                              simulated: device.type == .virtual)
        }
        .formStyle(.grouped)
    }
}

private struct GuestPlayButton: View {
    @ObservedObject var guest: GuestFirmware
    let action: () -> Void

    var body: some View {
        Button(action: action) {
            Image(systemName: guest.running ? "stop.fill" : "play.fill")
        }
        .buttonStyle(.borderless)
        .disabled(guest.installing)
        .accessibilityLabel(guest.running ? "Stop QEMU" : "Play QEMU")
        .help(guest.running ? "Stop QEMU" : "Start QEMU with serial controls")
    }
}

struct Aquarium: View {
    @ObservedObject var workspace: Workspace
    let device: Device
    @ObservedObject var serial: Serial
    @State private var holdTask: Task<Void, Never>?
    @State private var held = false

    private var menuState: FishUI {
        var state = workspace.menus[device.id] ?? fish_ui_init(FISH_EN)
        if device.type == .virtual {
            let usage = workspace.virtualFlashUsage(device.id)
            fish_ui_device(&state, device.id.uuidString.lowercased(), usage.used, usage.free)
        }
        return state
    }

    var body: some View {
        let isVirtual = device.type == .virtual
        let state = menuState
        let panel = Device.displays[device.panel].1
        let crossing = isVirtual ? workspace.crossingPreview(for: device.id) : nil
        let preview = state.screen == FISH_AQUARIUM || crossing?.passages.first?.solo == true ? crossing : nil
        let passages = preview?.passages ?? []
        let transporting = passages.first?.solo == true
        let snapshot = isVirtual ? preview?.snapshot ?? workspace.snapshots[device.id] : serial.snapshot
        let tank = snapshot.flatMap(Collection.decode) ?? Tank()
        let arrivals = isVirtual ? workspace.arrivalRoutes(for: device.id, snapshot: snapshot) : []

        VStack(spacing: 8) {
            TimelineView(.animation(minimumInterval: 1.0 / 24)) { _ in
                let time = ProcessInfo.processInfo.systemUptime
                Display(tank: tank, panel: panel, menu: state, now: time, seconds: time - workspace.startedAt,
                        batteryPercent: isVirtual ? Int32(FISH_VIRTUAL_BATTERY_PERCENT) : -1,
                        monochrome: Device.displays[device.panel].0 == "SSD1306 OLED",
                        passages: passages,
                        arrivals: arrivals,
                        portals: workspace.portals[device.id] ?? [],
                        anchor: AquariumAnchor(workspace: workspace, id: device.id))
            }
            HStack(spacing: 12) {
                key(.left, symbol: "chevron.left", title: "Left")
                    .keyboardShortcut(.leftArrow, modifiers: [])
                key(.ok, symbol: "circle", title: "OK")
                    .keyboardShortcut(.return, modifiers: [])
                    .help("Tap to select. Hold for the menu or to go back.")
                    .accessibilityAction(named: Text("Hold OK")) { send(.hold) }
                key(.right, symbol: "chevron.right", title: "Right")
                    .keyboardShortcut(.rightArrow, modifiers: [])
            }
            .disabled(transporting || (!isVirtual && !serial.connected))
            .opacity(transporting ? 0 : 1)
            .padding(.bottom, 8)
        }
        .background(.black)
        .environment(\.colorScheme, .dark)
        .onAppear {
            if !isVirtual && serial.snapshot == nil { serial.readSnapshot(preserveDraft: true) }
        }
        .onChange(of: serial.connected) { _, connected in
            if !isVirtual && connected && serial.snapshot == nil { serial.readSnapshot(preserveDraft: true) }
        }
        .onDisappear { holdTask?.cancel() }
        .onKeyPress(.escape) {
            guard isVirtual || serial.connected else { return .ignored }
            send(.hold)
            return .handled
        }
    }

    private func send(_ key: AquariumKey) {
        if device.type == .virtual {
            workspace.press(key, on: device.id)
        } else {
            serial.sendCommand("KEY " + key.rawValue)
        }
    }

    private func key(_ key: AquariumKey, symbol: String, title: String) -> some View {
        Button {
            if key == .ok && held {
                held = false
            } else {
                send(key)
            }
        } label: {
            Image(systemName: symbol)
                .font(.system(size: 13, weight: .semibold))
                .frame(width: 32, height: 32)
                .foregroundStyle(.white)
        }
        .buttonStyle(AquariumButtonStyle(onPress: key == .ok ? trackOK : nil))
        .accessibilityLabel(title)
    }

    private func trackOK(_ down: Bool) {
        holdTask?.cancel()
        if down {
            held = false
            holdTask = Task { @MainActor in
                do { try await Task.sleep(for: .milliseconds(550)) } catch { return }
                held = true
                send(.hold)
            }
        }
    }
}

struct AquariumAnchor: NSViewRepresentable {
    let workspace: Workspace
    let id: UUID

    func makeNSView(context: Context) -> NSView { NSView() }

    func updateNSView(_ view: NSView, context: Context) {
        workspace.registerCanvas(view, for: id)
    }
}

struct AquariumButtonStyle: ButtonStyle {
    var onPress: ((Bool) -> Void)? = nil

    func makeBody(configuration: Configuration) -> some View {
        configuration.label
            .background(.quaternary.opacity(configuration.isPressed ? 1 : 0.6),
                        in: RoundedRectangle(cornerRadius: 9))
            .overlay {
                RoundedRectangle(cornerRadius: 9).strokeBorder(.primary.opacity(0.13))
            }
            .contentShape(RoundedRectangle(cornerRadius: 9))
            .onChange(of: configuration.isPressed) { _, down in onPress?(down) }
    }
}

struct Display: View {
    var tank: Tank
    var panel: FishPanel
    var menu: FishUI
    var now: Double
    var seconds: Double
    var batteryPercent: Int32
    var monochrome = false
    var passages: [FishPassage]
    var arrivals: [FishArrival]
    var portals: [AquariumPortal]
    var anchor: AquariumAnchor?

    private var screenLabel: String {
        switch menu.screen {
        case FISH_DECOR: "Decor collection"
        case FISH_PLACE: "Place decoration"
        case FISH_HOME: "Main menu"
        case FISH_COLLECTION: "Collection"
        case FISH_ACTIONS: "Fish actions"
        case FISH_SETTINGS: "Settings and saved configuration"
        case FISH_DEVICE: "Firmware information"
        case FISH_SERIAL: "Serial Reader"
        case FISH_FLASH: "Flash Reader"
        case FISH_SOCIAL: "Account"
        case FISH_BOOK: "Fish guide"
        case FISH_BREED: "Breed"
        case FISH_FISHING: "Fishing"
        default: "Aquarium display"
        }
    }

    var body: some View {
        Canvas { context, size in
            if let pixels = renderedImage() {
                let image = Image(decorative: pixels, scale: 1).interpolation(.none)
                context.draw(image.resizable(), in: CGRect(origin: .zero, size: size))
            }
        }
        .frame(width: CGFloat(panel.width) * aquariumZoom, height: CGFloat(panel.height) * aquariumZoom)
        .background { if let anchor { anchor } }
        .accessibilityLabel(screenLabel)
    }

    private func renderedImage() -> CGImage? {
        var tank = tank
        var menu = menu
        var pixels = [UInt16](repeating: 0, count: Int(panel.width * panel.height))
        arrivals.withUnsafeBufferPointer { routes in
            let routeData = routes.isEmpty ? nil : routes.baseAddress
            passages.withUnsafeBufferPointer { active in
                fish_ui_render_crossings(&menu, &tank, panel.width, panel.height, 0, panel.height, now, seconds,
                                         batteryPercent, FirmwareImage.builtInVersion, active.baseAddress, Int32(active.count), routeData, &pixels)
            }
        }
        if monochrome {
            // Dark menu panels must stay black on the single-bit display.
            for i in pixels.indices {
                let rgb = Int(pixels[i])
                let light = 3 * (rgb >> 11) + 3 * ((rgb >> 5) & 63) + (rgb & 31)
                pixels[i] = light >= 112 ? 0xffff : 0
            }
        }
        if menu.screen == FISH_AQUARIUM, passages.first?.solo != true {
            for portal in portals {
                fish_draw_portal(panel.width, panel.height, 0, panel.height, portal.side, portal.top,
                                 portal.bottom, seconds, &pixels)
            }
        }
        return Self.image(pixels, width: Int(panel.width), height: Int(panel.height))
    }

    static func image(_ pixels: [UInt16], width: Int, height: Int) -> CGImage? {
        var rgb = Data(count: pixels.count * 4)
        rgb.withUnsafeMutableBytes { raw in
            let bytes = raw.bindMemory(to: UInt8.self)
            for (i, pixel) in pixels.enumerated() {
                let red = (pixel >> 11) & 31
                let green = (pixel >> 5) & 63
                let blue = pixel & 31
                bytes[i * 4] = UInt8((red << 3) | (red >> 2))
                bytes[i * 4 + 1] = UInt8((green << 2) | (green >> 4))
                bytes[i * 4 + 2] = UInt8((blue << 3) | (blue >> 2))
                bytes[i * 4 + 3] = 255
            }
        }
        guard let provider = CGDataProvider(data: rgb as CFData) else { return nil }
        return CGImage(width: width, height: height, bitsPerComponent: 8,
                       bitsPerPixel: 32, bytesPerRow: width * 4, space: CGColorSpaceCreateDeviceRGB(),
                       bitmapInfo: CGBitmapInfo(rawValue: CGImageAlphaInfo.noneSkipLast.rawValue),
                       provider: provider, decode: nil, shouldInterpolate: false, intent: .defaultIntent)
    }
}
