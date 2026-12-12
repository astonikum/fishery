import SwiftUI
import UniformTypeIdentifiers

struct FirmwareView: View {
    let device: Device
    @ObservedObject var serial: Serial
    @ObservedObject var guest: GuestFirmware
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
    @State private var bundled = false
    @State private var dev = false

    private var virtual: Bool { device.type == .virtual }
    private var erasesGuest: Bool { virtual && guest.installed && !application }
    private var busy: Bool { loading || guest.installing || serial.flashing }
    private var canUpload: Bool {
        guard !busy, !guest.running, !serial.pending else { return false }
        if !virtual && serial.path.isEmpty { return false }
        return bundled || (image != nil && offset != nil)
    }

    private var offset: Int? {
        if !application { return 0 }
        let hex = address.trimmingCharacters(in: .whitespacesAndNewlines).lowercased()
        return Int(hex.hasPrefix("0x") ? String(hex.dropFirst(2)) : hex, radix: 16)
    }

    var body: some View {
        Form {
            Section("Firmware source") {
                Picker("Fishery edition", selection: $dev) {
                    Text("Standard").tag(false)
                    Text("Dev").tag(true)
                }
                .pickerStyle(.segmented)
                .disabled(busy)
                if dev {
                    Text("Developer menu with Serial Reader and Flash Reader.")
                        .font(.caption).foregroundStyle(.secondary)
                }
                HStack {
                    Button("Choose BIN…") { picking = true }
                    if virtual {
                        Button("Use local QEMU build") {
                            perform {
                                let profile = (device.panel == 1 ? "qemu-135" : device.panel == 2 ? "qemu-172" : "qemu") + (dev ? "-dev" : "")
                                let file = FirmwareImage.buildRoot.appendingPathComponent("firmware-\(profile)/fishery.bin")
                                guard FileManager.default.fileExists(atPath: file.path) else {
                                    throw FirmwareError("Build the virtual firmware with scripts/build-firmware.sh \(profile) first.")
                                }
                                select(try FirmwareImage(file: file, name: "Fishery · \(profile)"))
                            }
                        }
                    } else {
                        Button("Use local Fishery build") {
                            perform {
                                guard let folder = FirmwareImage.localBuildDirectory(panel: device.panel, dev: dev) else {
                                    throw FirmwareError("Select an ESP32 upload profile.")
                                }
                                image = try FirmwareImage(file: folder.appendingPathComponent("fishery.bin"))
                                bundled = true
                            }
                        }
                    }
                    if bundled { Text("Local Fishery build").lineLimit(1) }
                    else if let image { Text(image.name).lineLimit(1) }
                }
                if let image {
                    if image.versions.isEmpty {
                        LabeledContent("Version in BIN", value: "Unavailable")
                    } else {
                        ForEach(image.versions) { version in
                            let label = version.offset == 0 ? "Version in BIN"
                                : "Version at " + String(format: "0x%x", version.offset)
                            LabeledContent(label, value: version.value)
                        }
                    }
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

            if !bundled {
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
            }

            Section("Destination") {
                let board = virtual ? "Virtual ESP32" : "ESP32"
                LabeledContent("Board", value: "\(board) · \(Device.label(device.panel))")
                Button("Upload…") { confirmation = true }
                    .disabled(!canUpload)
                    .help(!virtual && serial.path.isEmpty ? "Select the USB port in USB & Flash." : "Upload to this device.")
            }

            if !message.isEmpty {
                Text(message).foregroundStyle(.secondary).textSelection(.enabled)
            }
            if !virtual && serial.path.isEmpty {
                Text("Choose the USB port in USB & Flash.").font(.caption).foregroundStyle(.secondary)
            }
            if virtual && guest.running {
                Text("Stop QEMU in the sidebar before uploading.").font(.caption).foregroundStyle(.secondary)
            }
        }
        .formStyle(.grouped)
        .onAppear {
            if image == nil && !virtual { address = "0x10000" }
        }
        .onChange(of: device.panel) { _, _ in resetSource() }
        .onChange(of: dev) { _, _ in resetSource() }
        .fileImporter(isPresented: $picking, allowedContentTypes: [UTType(filenameExtension: "bin") ?? .data]) { result in
            perform {
                let url = try result.get()
                let accessed = url.startAccessingSecurityScopedResource()
                defer { if accessed { url.stopAccessingSecurityScopedResource() } }
                select(try FirmwareImage(file: url))
            }
        }
        .confirmationDialog("Install firmware?", isPresented: $confirmation, titleVisibility: .visible) {
            Button(erasesGuest ? "Erase and install" : "Write firmware", role: .destructive, action: install)
        } message: {
            if erasesGuest {
                Text("This replaces all flash on \(device.displayName), including fish, decor, settings and the device UUID. To keep them, use the virtual application BIN without -full at 0x120000.")
            } else if bundled {
                Text("Write the Fishery bootloader, partition table and application to \(device.displayName).")
            } else {
                let location = offset.map { String(format: "0x%x", $0) } ?? ""
                Text("\(image?.name ?? "") → \(device.displayName), \(location). This replaces data at the target address.")
            }
        }
    }

    private func select(_ image: FirmwareImage, from asset: FirmwareImage.Asset? = nil) {
        self.image = image
        bundled = false
        application = image.data.first == 0xe9
        if application {
            let knownFisheryRelease = asset?.browser_download_url.path.lowercased()
                .hasPrefix("/astonikum/fishery/releases/") == true
            address = virtual || knownFisheryRelease || image.name.hasPrefix("fishery-") ? "0x120000" : "0x10000"
        }
    }

    private func resetSource() {
        image = nil
        bundled = false
        assets = []
        assetID = nil
        message = ""
    }

    private func findAssets() {
        guard !loading else { return }
        let typed = github.trimmingCharacters(in: .whitespacesAndNewlines)
        let url = typed.isEmpty ? FirmwareImage.projectRepository : typed
        assets = []
        assetID = nil
        work(whileFlashing: true) {
            let found = try await FirmwareImage.assets(from: url)
            let panel = device.panel == 1 ? 135 : device.panel == 2 ? 172 : 240
            let prefix = virtual ? "fishery-virtual-" : "fishery-"
            let suffix = dev ? "-dev.bin" : ".bin"
            assets = found.filter { asset in
                let name = asset.name.lowercased()
                guard name.hasPrefix("fishery-") else { return true }
                return name.hasPrefix("fishery-virtual-") == virtual &&
                       !name.hasSuffix("-full.bin") && name.hasSuffix("-dev.bin") == dev
            }
            guard !assets.isEmpty else { throw FirmwareError("No matching BIN for this board and edition.") }
            assetID = (assets.first { $0.name == prefix + String(panel) + suffix } ?? assets.first)?.id
        }
    }

    private func download() {
        guard let asset = assets.first(where: { $0.id == assetID }) else { return }
        work(whileFlashing: true) { select(try await FirmwareImage.download(asset), from: asset) }
    }

    private func install() {
        guard canUpload else { return }
        if bundled {
            serial.upload(panel: device.panel, dev: dev, to: serial.path)
            return
        }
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
