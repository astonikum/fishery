import AppKit
import SwiftUI
import UniformTypeIdentifiers

struct FirmwareView: View {
    let workspace: Workspace
    let device: Device
    @ObservedObject var serial: Serial
    @ObservedObject var guest: GuestFirmware
    @Environment(\.openWindow) private var openWindow
    @State private var ports = Serial.ports()
    @State private var picking = false
    @State private var confirmation = false
    @State private var loading = false
    @State private var github = FirmwareImage.projectRepository
    @State private var assets: [FirmwareImage.Asset] = []
    @State private var assetID: URL?
    @State private var image: FirmwareImage?
    @State private var application = true
    @State private var address = "0x120000"
    @State private var message = ""
    @State private var command = ""
    @State private var headless = false
    @State private var findRequest = 0

    private var virtual: Bool { device.type == .virtual }
    private var busy: Bool { loading || guest.installing || serial.flashing }
    private var offset: Int? {
        if !application { return 0 }
        let hex = address.trimmingCharacters(in: .whitespacesAndNewlines).lowercased()
        return Int(hex.hasPrefix("0x") ? String(hex.dropFirst(2)) : hex, radix: 16)
    }

    var body: some View {
        Form {
            Section("Firmware source") {
                HStack {
                    Button("Choose BIN…") { picking = true }
                    if let image { Text(image.name).lineLimit(1) }
                }
                HStack {
                    TextField("Public GitHub repository, release or BIN URL", text: $github)
                        .onSubmit(findAssets)
                    Button("Search GitHub", action: findAssets)
                    if loading { ProgressView().controlSize(.small) }
                }
                if !assets.isEmpty {
                    HStack {
                        Picker("Release file", selection: $assetID) {
                            ForEach(assets) { Text($0.name).tag(Optional($0.id)) }
                        }
                        Button("Download", action: download)
                    }
                }
            }
            .disabled(loading)

            Section("Flash layout") {
                Picker("Image type", selection: $application) {
                    Text("Application").tag(true)
                    Text("Full flash image").tag(false)
                }
                if application {
                    TextField("Hex address", text: $address)
                    Text("Use the address the bootloader starts from, for example 0x10000 or 0x120000. Writing an application does not change the active OTA slot.")
                        .font(.caption).foregroundStyle(.secondary)
                } else {
                    Text("Writes from 0x0 and can replace the bootloader, partition table and stored data.")
                        .font(.caption).foregroundStyle(.secondary)
                }
            }
            .disabled(busy)

            Section("Destination") {
                if virtual {
                    Text("Virtual ESP32 · 4 MiB").font(.headline)
                    Text("The QEMU flash is separate from the built-in aquarium. Use an ESP32 firmware that supports the peripherals you need in QEMU.")
                        .font(.caption).foregroundStyle(.secondary)
                    HStack {
                        Button(guest.running ? "Stop QEMU" : "Run in QEMU") {
                            if guest.running { guest.stop() }
                            else {
                                perform {
                                    try workspace.startGuest(for: device, headless: headless)
                                    if !headless { openWindow(value: device.id) }
                                }
                            }
                        }
                        .disabled(!guest.installed || guest.installing)
                        Toggle("Serial only", isOn: $headless).disabled(guest.running)
                    }
                } else {
                    HStack {
                        Picker("USB port", selection: $serial.path) {
                            Text("Select a USB port").tag("")
                            ForEach(ports, id: \.self) { Text($0).tag($0) }
                        }
                        Button("Refresh", systemImage: "arrow.clockwise") {
                            ports = Serial.ports()
                            if !ports.contains(serial.path) && !serial.connected { serial.path = "" }
                        }.labelStyle(.iconOnly)
                    }
                    .disabled(serial.connected || serial.flashing)
                }
                Button(virtual ? "Install on virtual ESP32…" : "Write to ESP32…") { confirmation = true }
                    .disabled(busy || guest.running || serial.pending || image == nil || offset == nil ||
                              (!virtual && serial.path.isEmpty))
            }

            if !message.isEmpty {
                Text(message).foregroundStyle(.secondary).textSelection(.enabled)
            }
            if virtual && (guest.installed || !guest.console.isEmpty) {
                Section("QEMU serial console") {
                    Button("Find", systemImage: "magnifyingglass") { findRequest += 1 }
                        .help("Find text in the QEMU console")
                    QEMUSerialConsole(text: guest.console, findRequest: findRequest)
                        .frame(height: 220)
                    if guest.running {
                        HStack {
                            TextField("Serial command", text: $command).onSubmit(send)
                            Button("Send", action: send)
                        }
                    }
                }
            } else if !virtual && !serial.log.isEmpty {
                Section("USB log") {
                    TextEditor(text: .constant(serial.log.suffix(60).joined(separator: "\n")))
                        .font(.system(.caption, design: .monospaced))
                        .frame(minHeight: 115)
                }
            }
        }
        .formStyle(.grouped)
        .onAppear {
            if image == nil && !virtual { address = "0x10000" }
        }
        .fileImporter(isPresented: $picking, allowedContentTypes: [UTType(filenameExtension: "bin") ?? .data]) { result in
            perform {
                let url = try result.get()
                let accessed = url.startAccessingSecurityScopedResource()
                defer { if accessed { url.stopAccessingSecurityScopedResource() } }
                select(try FirmwareImage(file: url))
            }
        }
        .confirmationDialog("Install firmware?", isPresented: $confirmation, titleVisibility: .visible) {
            Button("Write firmware", role: .destructive, action: install)
        } message: {
            let location = offset.map { String(format: "0x%x", $0) } ?? ""
            Text("\(image?.name ?? "") → \(device.displayName), \(location). This replaces data at the target address.")
        }
    }

    private func select(_ image: FirmwareImage, from asset: FirmwareImage.Asset? = nil) {
        self.image = image
        application = image.data.first == 0xe9
        if application {
            let knownFisheryRelease = asset?.browser_download_url.path.lowercased()
                .hasPrefix("/astonikum/fishery/releases/") == true
            address = virtual || knownFisheryRelease ? "0x120000" : "0x10000"
        }
    }

    private func findAssets() {
        guard !loading else { return }
        let typed = github.trimmingCharacters(in: .whitespacesAndNewlines)
        let url = typed.isEmpty ? FirmwareImage.projectRepository : typed
        assets = []
        assetID = nil
        work(whileFlashing: true) {
            assets = try await FirmwareImage.assets(from: url)
            let panel = device.panel == 1 ? 135 : device.panel == 2 ? 172 : 240
            let preferred = virtual
                ? "fishery-virtual-\(panel)\(guest.installed ? "" : "-full").bin"
                : "fishery-\(panel).bin"
            assetID = (assets.first { $0.name == preferred } ?? assets.first)?.id
        }
    }

    private func download() {
        guard let asset = assets.first(where: { $0.id == assetID }) else { return }
        work(whileFlashing: true) { select(try await FirmwareImage.download(asset), from: asset) }
    }

    private func install() {
        guard let offset, let image else { return }
        let application = application
        let port = serial.path
        work {
            if virtual {
                try await guest.install(image, offset: offset, application: application)
            } else {
                try image.validate(offset: offset, capacity: FirmwareImage.maxBytes, application: application)
                try serial.upload(image: image, offset: offset, to: port)
            }
        }
    }

    private func send() {
        guest.send(command)
        command = ""
    }

    private func perform(_ action: () throws -> Void) {
        message = ""
        do { try action() }
        catch { message = error.localizedDescription }
    }

    private func work(whileFlashing: Bool = false, _ action: @escaping @MainActor () async throws -> Void) {
        guard !loading, whileFlashing || !busy else { return }
        loading = true
        message = ""
        Task {
            defer { loading = false }
            do { try await action() }
            catch { message = error.localizedDescription }
        }
    }
}


private struct QEMUSerialConsole: NSViewRepresentable {
    let text: String
    let findRequest: Int

    final class Coordinator {
        var handledFindRequest = 0
    }

    func makeCoordinator() -> Coordinator { Coordinator() }

    func makeNSView(context: Context) -> NSScrollView {
        let scroll = NSTextView.scrollableTextView()
        scroll.hasVerticalScroller = true
        if let editor = scroll.documentView as? NSTextView {
            editor.font = .monospacedSystemFont(ofSize: 11, weight: .regular)
            editor.textColor = .white
            editor.backgroundColor = NSColor(white: 0.08, alpha: 1)
            scroll.drawsBackground = true
            scroll.backgroundColor = editor.backgroundColor
            editor.isEditable = false
            editor.isSelectable = true
            editor.usesFindBar = true
            editor.isIncrementalSearchingEnabled = true
            editor.textContainerInset = NSSize(width: 6, height: 6)
        }
        return scroll
    }

    func updateNSView(_ scroll: NSScrollView, context: Context) {
        guard let editor = scroll.documentView as? NSTextView else { return }
        if editor.string != text {
            let atBottom = editor.string.isEmpty || scroll.documentVisibleRect.maxY >= editor.bounds.maxY - 20
            let old = editor.string
            if text.hasPrefix(old) {
                let storage = editor.textStorage
                let end = storage?.length ?? 0
                let appended = NSAttributedString(string: String(text.dropFirst(old.count)),
                                                  attributes: [.foregroundColor: NSColor.white,
                                                               .font: NSFont.monospacedSystemFont(ofSize: 11, weight: .regular)])
                storage?.replaceCharacters(in: NSRange(location: end, length: 0), with: appended)
            } else {
                editor.string = text
                editor.textColor = .white
            }
            if atBottom && !scroll.isFindBarVisible {
                editor.scrollRangeToVisible(NSRange(location: (text as NSString).length, length: 0))
            }
        }
        if findRequest != context.coordinator.handledFindRequest {
            context.coordinator.handledFindRequest = findRequest
            editor.window?.makeFirstResponder(editor)
            let item = NSMenuItem()
            item.tag = NSTextFinder.Action.showFindInterface.rawValue
            editor.performFindPanelAction(item)
        }
    }
}
