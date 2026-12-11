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

        WindowGroup("Aquarium", for: UUID.self) { $id in
            if let device = workspace.devices.first(where: { $0.id == id }) {
                Aquarium(workspace: workspace, device: device, serial: workspace.serial(for: device))
                    .navigationTitle(device.displayName)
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
                                Button {
                                    openWindow(value: device.id)
                                } label: {
                                    Image(systemName: "play.fill")
                                }
                                .buttonStyle(.borderless)
                                .accessibilityLabel("Play \(device.displayName)")
                                .help("Open aquarium window")
                            }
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
                        ForEach(["Settings", "USB & Flash"], id: \.self) { Text($0) }
                    }
                    .pickerStyle(.segmented)
                    .labelsHidden()
                    .frame(maxWidth: 370)
                    .padding(14)
                    Divider()
                    if tab == "Settings" {
                        DeviceSettings(workspace: workspace, device: device).id(device.id)
                    } else {
                        Hardware(device: device, serial: workspace.serial(for: device)).id(device.id)
                    }
                }
                .navigationTitle(device.displayName)
            } else {
                ContentUnavailableView("Select a device", systemImage: "display")
            }
        }
        .onAppear { if selected == nil { selected = workspace.devices.first?.id } }
        .alert("Fishery Storage", isPresented: Binding(
            get: { workspace.error != nil },
            set: { if !$0 { workspace.error = nil } }
        )) {
            Button("Close", role: .cancel) {}
        } message: { Text(workspace.error ?? "") }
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
    @ObservedObject var workspace: Workspace
    let device: Device
    @State private var name = ""

    var body: some View {
        Form {
            Section("Device") {
                HStack {
                    TextField("Device name", text: $name)
                        .onSubmit(rename)
                    Button("Rename", action: rename)
                        .disabled(cleanName.isEmpty || cleanName == device.displayName)
                }
            }
            Section("Display") {
                Picker("Model", selection: Binding(get: { device.panel }, set: {
                    var next = device
                    next.panel = $0
                    workspace.update(next)
                })) {
                    let count = device.type == .virtual ? Device.displays.count : Int(fish_panel_count())
                    ForEach(0..<count, id: \.self) { Text(Device.label($0)).tag($0) }
                }
            }
        }
        .formStyle(.grouped)
        .onAppear { name = device.displayName }
    }

    private var cleanName: String { name.trimmingCharacters(in: .whitespacesAndNewlines) }

    private func rename() {
        guard !cleanName.isEmpty, cleanName != device.displayName else { return }
        var next = device
        next.name = cleanName
        workspace.update(next)
        name = next.name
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
            fish_ui_device(&state, device.id.uuidString.lowercased(), -1, -1)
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
                        anchor: isVirtual ? AquariumAnchor(workspace: workspace, id: device.id) : nil)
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
        case FISH_SETTINGS: "Device language"
        case FISH_DEVICE: "Device information"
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
                                         batteryPercent, "0.3.0", active.baseAddress, Int32(active.count), routeData, &pixels)
            }
        }
        if monochrome {
            for i in pixels.indices where pixels[i] != 0 { pixels[i] = 0xffff }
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
