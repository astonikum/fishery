import AppKit
import FishCore
import Foundation

enum DeviceKind: String, Codable, CaseIterable {
    case virtual, physical

    var title: String { self == .virtual ? "Virtual" : "Physical" }
    var icon: String { self == .virtual ? "display" : "cable.connector" }
}

struct Device: Codable, Identifiable {
    var id = UUID()
    var name: String
    var panel = 0
    var kind: DeviceKind?
    var russian: Bool?

    var type: DeviceKind { kind ?? .virtual }

    var displayName: String {
        // Translate old generated names on display without rewriting the stored profile.
        if name == "Первый аквариум" { return "First Aquarium" }
        let prefix = "Аквариум "
        if name.hasPrefix(prefix), let number = Int(name.dropFirst(prefix.count)),
           name == prefix + String(number) {
            return "Aquarium \(number)"
        }
        return name
    }

    static let displays: [(String, FishPanel)] = {
        let native = (0..<Int(fish_panel_count())).map { ("ST7789", fish_panel(Int32($0))) }
        let preview: [(String, Int32, Int32)] = [
            ("ST7789", 240, 280), ("ST7789", 240, 320), ("ST7789", 320, 240),
            ("ST7735", 128, 128), ("ST7735", 128, 160), ("ST7735", 160, 128),
            ("ILI9341", 320, 240), ("SSD1306 OLED", 128, 64)
        ]
        return native + preview.map { name, width, height in
            (name, FishPanel(width: width, height: height, x_gap: 0, y_gap: 0,
                             swap_xy: false, mirror_x: false, mirror_y: false))
        }
    }()

    static func label(_ index: Int) -> String {
        let (name, panel) = displays[index]
        return "\(name) · \(panel.width) × \(panel.height)"
    }
}

enum AquariumKey: String {
    case left = "LEFT", ok = "OK", right = "RIGHT", hold = "HOLD"

    var input: FishKey {
        switch self {
        case .left: FISH_LEFT
        case .ok: FISH_OK
        case .right: FISH_RIGHT
        case .hold: FISH_HOLD
        }
    }
}

struct Entry: Identifiable {
    var id: String
    var name: String
    var favorite: Bool

    var genome: [Int] {
        let chars = Array(id)
        return stride(from: 0, to: chars.count, by: 2).compactMap {
            Int(String(chars[$0...($0 + 1)]), radix: 16)
        }
    }

    var record: String { id + (favorite ? "1" : "0") }

    var designName: String {
        let bytes = genome
        return String(cString: fish_design_name(Int32(bytes[0]), Int32(bytes[1])))
    }
}

enum Collection {
    static func decode(_ text: String) -> Tank? {
        var tank = Tank()
        return fish_decode(text, &tank) ? tank : nil
    }

    static func encode(_ tank: Tank) -> String {
        var tank = tank
        var output = [CChar](repeating: 0, count: Int(FISH_SNAPSHOT_CAP))
        fish_encode(&tank, &output)
        return String(cString: output)
    }

    static func fish(in record: String) -> Fish? {
        guard var tank = decode("FISH1" + record), tank.count == 1 else { return nil }
        return withUnsafeBytes(of: &tank.items) { $0.load(as: Fish.self) }
    }

    static func demo() -> String {
        var tank = Tank()
        fish_demo(&tank)
        return encode(tank)
    }

    static func entries(_ text: String) -> [Entry] {
        guard var tank = decode(text) else { return [] }
        let names = withUnsafePointer(to: &tank.items) { tuple in
            tuple.withMemoryRebound(to: Fish.self, capacity: Int(FISH_MAX)) { fish in
                (0..<Int(tank.count)).map { String(cString: fish_name(fish + $0)) }
            }
        }
        let records = Array(text.dropFirst(5))
        return names.enumerated().map { index, name in
            let i = index * 25
            return Entry(id: String(records[i..<(i + 24)]), name: name, favorite: records[i + 24] == "1")
        }
    }

    static func randomFish() -> Entry {
        var tank = Tank()
        withUnsafeMutablePointer(to: &tank.items) { tuple in
            tuple.withMemoryRebound(to: Fish.self, capacity: Int(FISH_MAX)) {
                fish_generate($0, UInt32.random(in: .min ... .max))
            }
        }
        tank.count = 1
        return entries(encode(tank))[0]
    }

    static func appending(_ records: String, to text: String) -> String {
        var result = text
        result.insert(contentsOf: records, at: result.firstIndex(of: ":") ?? result.endIndex)
        return result
    }

    static func addingFish(to text: String) -> String {
        let existing = entries(text)
        guard existing.count < Int(FISH_MAX) else { return text }
        var entry: Entry
        repeat {
            entry = randomFish()
        } while existing.contains(where: { $0.id == entry.id })
        return appending(entry.record, to: text)
    }

    static func addingShowcase(to text: String) -> String {
        let existing = entries(text)
        let designs = entries(demo()).filter { candidate in
            !existing.contains(where: { $0.id == candidate.id })
        }
        let count = Int(FISH_MAX) - existing.count
        return appending(designs.prefix(count).map(\.record).joined(), to: text)
    }

    static func replacing(_ text: String, entry: Entry, with replacement: String?) -> String {
        let suffix = text.firstIndex(of: ":").map { String(text[$0...]) } ?? ""
        return "FISH1" + entries(text).compactMap { $0.id == entry.id ? replacement : $0.record }.joined() + suffix
    }

    static func record(genome: [Int], favorite: Bool) -> String {
        genome.map { String(format: "%02x", $0) }.joined() + (favorite ? "1" : "0")
    }

}

let aquariumZoom: CGFloat = 2

struct AquariumPortal: Equatable {
    let side, top, bottom: Int32
}

final class Workspace: ObservableObject {
    private struct Seam: Hashable {
        let left: UUID
        let right: UUID
    }

    private struct Crossing {
        let seam: Seam
        let screenY: CGFloat
        let source: UUID
        let target: UUID
        let entry: Entry
        let departure: FishPassage
        let arrival: FishPassage
        let clearsAt: Double
        let margin: CGFloat

        func involves(_ id: UUID) -> Bool { source == id || target == id }
    }

    private struct Retreat {
        let id: UUID
        let genome: String
        let departure: FishPassage
        let arrival: FishPassage
        let clearsAt: Double
    }

    private final class CanvasReference {
        weak var view: NSView?
        init(_ view: NSView) { self.view = view }
    }

    @Published private(set) var devices: [Device] = []
    @Published private(set) var snapshots: [UUID: String] = [:]
    @Published var error: String?
    private var connections: [UUID: Serial] = [:]
    private var guestFrames: [UUID: CGRect] = [:]
    private var guests: [UUID: GuestFirmware] = [:]
    @MainActor private lazy var aquariumLAN = AquariumLAN { [weak self] packet in
        guard let self else { return }
        for receiver in self.guests.values where receiver.running {
            receiver.serial.deliverLAN(packet)
        }
    }
    @Published private(set) var menus: [UUID: FishUI] = [:]
    let startedAt = ProcessInfo.processInfo.systemUptime
    private let folder: URL
    private var index: URL { folder.appendingPathComponent("devices.json") }
    private var journal: URL { folder.appendingPathComponent("transfer.json") }
    private var canvases: [UUID: CanvasReference] = [:]
    private var radioPairs: [Seam: (left: String, right: String, commands: [UUID: String])] = [:]
    @Published private var crossings: [Crossing] = []
    @Published private var retreats: [Retreat] = []
    private var arrivals: [UUID: [String: FishArrival]] = [:]
    private var routePanels: [UUID: Int] = [:]
    @Published private(set) var portals: [UUID: [AquariumPortal]] = [:]
    private var proximityTimer: Timer?

    init(folder: URL = URL.applicationSupportDirectory.appendingPathComponent("Fishery")) {
        self.folder = folder
        do {
            try FileManager.default.createDirectory(at: folder, withIntermediateDirectories: true)
            try flushTransfer()
            if FileManager.default.fileExists(atPath: index.path) {
                let saved = try JSONDecoder().decode([Device].self, from: Data(contentsOf: index))
                guard Set(saved.map(\.id)).count == saved.count,
                      saved.allSatisfy({ Device.displays.indices.contains($0.panel) }) else {
                    throw CocoaError(.fileReadCorruptFile)
                }
                devices = saved
                for device in devices where device.type == .virtual {
                    menus[device.id] = virtualMenu(device)
                    do {
                        let text = try String(contentsOf: flash(device.id), encoding: .utf8)
                        guard Collection.decode(text) != nil else { throw CocoaError(.fileReadCorruptFile) }
                        snapshots[device.id] = text
                    } catch {
                        self.error = "\(device.displayName): \(error.localizedDescription)"
                    }
                }
            } else {
                _ = add(name: "First Aquarium")
            }
        } catch {
            self.error = error.localizedDescription
        }
        let timer = Timer(timeInterval: 0.08, repeats: true) { [weak self] _ in self?.checkProximity() }
        RunLoop.main.add(timer, forMode: .common)
        proximityTimer = timer
    }

    deinit { proximityTimer?.invalidate() }

    private func localTime() -> FishClock {
        let now = Date()
        let hour = Calendar.current.component(.hour, from: now)
        return FishClock(hour: UInt32(now.timeIntervalSince1970 / 3600), night: hour < 6 || hour >= 21)
    }

    private func guideFile(_ id: UUID) -> URL {
        folder.appendingPathComponent(id.uuidString + ".guide")
    }

    private func storeGuide(_ menu: FishUI, id: UUID) {
        let data = withUnsafeBytes(of: menu.book) { Data($0) }
        do { try data.write(to: guideFile(id), options: .atomic) }
        catch { self.error = error.localizedDescription }
    }

    private func virtualMenu(_ device: Device) -> FishUI {
        var menu = fish_ui_init(device.russian == true ? FISH_RU : FISH_EN)
        menu.clock = localTime()
        if let data = try? Data(contentsOf: guideFile(device.id)), data.count == MemoryLayout<FishBook>.size {
            _ = withUnsafeMutableBytes(of: &menu.book) { data.copyBytes(to: $0) }
        }
        menu.virtual_device = true
        menu.update = FISH_UPDATE_IDLE
        return menu
    }

    func virtualFlashUsage(_ id: UUID) -> (used: Int32, free: Int32) {
        guard let bytes = snapshots[id]?.utf8.count else { return (-1, -1) }
        return (Int32(bytes), Int32(max(0, Int(FISH_SNAPSHOT_CAP) - 1 - bytes)))
    }

    private func flash(_ id: UUID) -> URL {
        folder.appendingPathComponent(id.uuidString + ".flash")
    }

    private func flushTransfer() throws {
        guard FileManager.default.fileExists(atPath: journal.path) else { return }
        let updates = try JSONDecoder().decode([UUID: String].self, from: Data(contentsOf: journal))
        guard updates.count == 2, updates.values.allSatisfy({ Collection.decode($0) != nil }) else {
            throw CocoaError(.fileReadCorruptFile)
        }
        for (id, snapshot) in updates {
            try Data(snapshot.utf8).write(to: flash(id), options: .atomic)
        }
        try FileManager.default.removeItem(at: journal)
    }

    private func writeSnapshot(_ snapshot: String, on id: UUID) throws {
        try flushTransfer()
        try Data(snapshot.utf8).write(to: flash(id), options: .atomic)
        snapshots[id] = snapshot
    }

    private func writeIndex(_ next: [Device]) throws {
        try JSONEncoder().encode(next).write(to: index, options: .atomic)
        devices = next
    }

    func add(name: String, kind: DeviceKind = .virtual) -> UUID? {
        guard !devices.isEmpty || !FileManager.default.fileExists(atPath: index.path) else {
            error = "Couldn't open the device list."
            return nil
        }
        let device = Device(name: name, kind: kind)
        do {
            if kind == .virtual {
                let text = Collection.encode(Tank())
                try writeSnapshot(text, on: device.id)
                menus[device.id] = virtualMenu(device)
            }
            try writeIndex(devices + [device])
            return device.id
        } catch {
            self.error = error.localizedDescription
            return nil
        }
    }

    func update(_ device: Device) {
        do {
            try writeIndex(devices.map { $0.id == device.id ? device : $0 })
        } catch {
            self.error = error.localizedDescription
        }
    }

    @MainActor
    func remove(_ id: UUID) -> Bool {
        guard devices.contains(where: { $0.id == id }) else { return false }
        let connection = connections[id]
        let guest = guests[id]
        let preview = canvases[id]?.view?.window
        guard connection?.flashing != true, connection?.pending != true,
              guest?.installing != true, guest?.serial.pending != true else {
            error = "Wait for the current serial operation or firmware upload to finish."
            return false
        }
        do {
            try flushTransfer()
            try writeIndex(devices.filter { $0.id != id })
        } catch {
            self.error = error.localizedDescription
            return false
        }

        guest?.stop()
        connection?.detachDevice()
        preview?.close()
        guestFrames.removeValue(forKey: id)
        guests.removeValue(forKey: id)
        connections.removeValue(forKey: id)
        canvases.removeValue(forKey: id)
        snapshots.removeValue(forKey: id)
        menus.removeValue(forKey: id)
        arrivals.removeValue(forKey: id)
        routePanels.removeValue(forKey: id)
        portals.removeValue(forKey: id)
        radioPairs = radioPairs.filter { $0.key.left != id && $0.key.right != id }
        crossings.removeAll { $0.involves(id) }
        retreats.removeAll { $0.id == id }
        return true
    }

    @discardableResult
    func press(_ key: AquariumKey, on id: UUID) -> Bool {
        guard var menu = menus[id] else { return false }
        if crossings.contains(where: { $0.departure.solo && $0.involves(id) }) {
            return true
        }
        let stored = snapshots[id]
        var tank = stored.flatMap(Collection.decode) ?? Tank()
        let now = ProcessInfo.processInfo.systemUptime
        let previousBook = menu.book
        menu.clock = localTime()
        let change = fish_ui_key(&menu, &tank, key.input, now)
        if withUnsafeBytes(of: previousBook, { Data($0) }) != withUnsafeBytes(of: menu.book, { Data($0) }) {
            storeGuide(menu, id: id)
        }
        do {
            if change == FISH_UI_SAVE_TANK {
                guard stored != nil else { return false }
                let next = Collection.encode(tank)
                try writeSnapshot(next, on: id)
            } else if change == FISH_UI_SAVE_LANGUAGE {
                var next = devices
                guard let index = next.firstIndex(where: { $0.id == id }) else { return false }
                next[index].russian = menu.language == FISH_RU
                try writeIndex(next)
            } else if change == FISH_UI_UPDATE {
                if menu.update == FISH_UPDATE_AVAILABLE {
                    if let release = URL(string: FirmwareImage.projectRepository + "/releases/latest") {
                        NSWorkspace.shared.open(release)
                    }
                } else {
                    menu.update = FISH_UPDATE_CHECKING
                    Task { @MainActor [weak self] in
                        do {
                            let latest = try await FirmwareImage.latestProjectVersion()
                            let newer = latest.compare(FirmwareImage.builtInVersion, options: .numeric) == .orderedDescending
                            self?.menus[id]?.update = newer ? FISH_UPDATE_AVAILABLE : FISH_UPDATE_CURRENT
                        } catch {
                            self?.menus[id]?.update = FISH_UPDATE_FAILED
                        }
                    }
                }
            } else if change == FISH_UI_TRANSPORT {
                if !transportFish(Int(menu.fish), from: id, now: now - startedAt) {
                    menu.transport_failed_until = now + 1.5
                }
            }
            menus[id] = menu
            return true
        } catch {
            self.error = error.localizedDescription
            return false
        }
    }

    @MainActor
    func guest(for device: Device) -> GuestFirmware {
        if let guest = guests[device.id] { return guest }
        let flash = folder.appendingPathComponent(device.id.uuidString + ".esp32.flash")
        let guest = GuestFirmware(flash: flash)
        if device.type == .virtual {
            let id = device.id
            guest.onWindowChange = { [weak self] frame in self?.guestFrames[id] = frame }
            guest.serial.broadcastLAN = { [weak self] packet in
                guard let self else { return }
                self.aquariumLAN.broadcast(packet)
                for (other, receiver) in self.guests where other != id && receiver.running {
                    receiver.serial.deliverLAN(packet)
                }
            }
            connections[id] = guest.serial
        }
        guests[device.id] = guest
        return guest
    }

    @MainActor
    func serial(for device: Device) -> Serial {
        if device.type == .virtual { return guest(for: device).serial }
        if let existing = connections[device.id] { return existing }
        let serial = Serial()
        connections[device.id] = serial
        return serial
    }

    private func virtualCommand(_ line: String, on id: UUID) -> String {
        let command = line.split(separator: " ").map(String.init)
        switch command.first {
        case "HELP" where command.count == 1:
            return "OK INFO, DEVICE, UI, GET, PUT <base> <next>, KEY LEFT|OK|RIGHT|HOLD, HELP"
        case "INFO" where command.count == 1:
            guard let device = devices.first(where: { $0.id == id }) else { return "ERR DEVICE" }
            let display = Device.displays[device.panel].1
            let status = snapshots[id] == nil ? "ERROR" : "OK"
            return "INFO FISHERY/1 VIRTUAL \(display.width)x\(display.height) FLASH=\(status)"
        case "DEVICE" where command.count == 1:
            let usage = virtualFlashUsage(id)
            return "DEVICE FW=\(FirmwareImage.builtInVersion) UUID=\(id.uuidString.lowercased()) USED=\(usage.used) FREE=\(usage.free)"
        case "UI" where command.count == 1:
            guard let menu = menus[id] else { return "ERR DEVICE" }
            let screen = String(cString: fish_ui_screen_name(menu.screen))
            let language = menu.language == FISH_RU ? "RU" : "EN"
            let item = menu.screen == FISH_HOME ? menu.tab : menu.action
            return "UI \(screen) \(language) FISH=\(menu.fish) ITEM=\(item) BATTERY=\(FISH_VIRTUAL_BATTERY_PERCENT)"
        case "GET" where command.count == 1:
            return snapshots[id] ?? "ERR STORAGE_UNAVAILABLE"
        case "KEY" where command.count == 2:
            guard let key = AquariumKey(rawValue: command[1]) else { return "ERR KEY" }
            return press(key, on: id) ? "OK KEY \(key.rawValue)" : "ERR WRITE"
        case "PUT":
            guard command.count == 3, Collection.decode(command[2]) != nil else { return "ERR FORMAT" }
            guard let current = snapshots[id] else { return "ERR STORAGE_UNAVAILABLE" }
            guard current == command[1] else { return "ERR STALE" }
            if current == command[2] { return "OK SAVED" }
            do {
                try writeSnapshot(command[2], on: id)
                if let position = menus[id]?.fish,
                   position >= Collection.entries(command[2]).count {
                    menus[id]?.fish = 0
                    menus[id]?.direction = 0
                    if menus[id]?.screen == FISH_ACTIONS { menus[id]?.screen = FISH_COLLECTION }
                }
                return "OK SAVED"
            } catch {
                self.error = error.localizedDescription
                return "ERR WRITE"
            }
        default:
            return "ERR COMMAND"
        }
    }

    func registerCanvas(_ view: NSView, for id: UUID) {
        if canvases[id]?.view !== view { canvases[id] = CanvasReference(view) }
    }

    func crossingPreview(for id: UUID) -> (snapshot: String, passages: [FishPassage])? {
        let active = crossings.filter { $0.involves(id) }
        let returning = retreats.filter { $0.id == id }
        guard !active.isEmpty || !returning.isEmpty, var snapshot = snapshots[id] else { return nil }
        let entries = Collection.entries(snapshot)
        var next = entries.count
        var passages = active.compactMap { crossing -> FishPassage? in
            if crossing.source == id {
                guard let index = entries.firstIndex(where: { $0.id == crossing.entry.id }) else { return nil }
                var departure = crossing.departure
                departure.index = Int32(index)
                return departure
            }
            guard next < Int(FISH_MAX), !entries.contains(where: { $0.id == crossing.entry.id }) else { return nil }
            var arrival = crossing.arrival
            arrival.index = Int32(next)
            next += 1
            snapshot = Collection.appending(crossing.entry.record, to: snapshot)
            return arrival
        }
        for retreat in returning {
            guard let index = entries.firstIndex(where: { $0.id == retreat.genome }) else { continue }
            var passage = retreat.departure
            passage.index = Int32(index)
            passages.append(passage)
        }
        return (snapshot, passages)
    }

    func arrivalRoutes(for id: UUID, snapshot: String?) -> [FishArrival] {
        guard let snapshot, let device = devices.first(where: { $0.id == id }) else { return [] }
        if routePanels[id] != device.panel, let stored = snapshots[id], var tank = Collection.decode(stored) {
            let panel = Device.displays[device.panel].1
            var routes = [FishArrival](repeating: FishArrival(), count: Int(tank.count))
            fish_assign_routes(&tank, panel.width, panel.height, &routes)
            arrivals[id] = Dictionary(zip(Collection.entries(stored).map(\.id), routes), uniquingKeysWith: { first, _ in first })
            routePanels[id] = device.panel
        }
        guard let routes = arrivals[id] else { return [] }
        return Collection.entries(snapshot).map { routes[$0.id] ?? FishArrival() }
    }

    private func connectionsOnScreen() -> (canvases: [UUID: CGRect], seams: Set<Seam>) {
        let visible = canvases.compactMapValues { reference -> (canvas: CGRect, frame: CGRect)? in
            guard let view = reference.view, let window = view.window, window.isVisible,
                  !window.isMiniaturized, !view.bounds.isEmpty else { return nil }
            return (window.convertToScreen(view.convert(view.bounds, to: nil)), window.frame)
        }
        return adjacentWindows(visible)
    }

    private func adjacentWindows(_ visible: [UUID: (canvas: CGRect, frame: CGRect)]) -> ([UUID: CGRect], Set<Seam>) {
        let onScreen = visible.mapValues(\.canvas)
        let ordered = visible.sorted { $0.value.frame.midX < $1.value.frame.midX }
        var seams: Set<Seam> = []
        for (index, (left, a)) in ordered.enumerated() {
            for (right, b) in ordered.dropFirst(index + 1) {
                guard abs(a.frame.maxX - b.frame.minX) <= 24,
                      min(a.canvas.maxY, b.canvas.maxY) - max(a.canvas.minY, b.canvas.minY) >= 24 else { continue }
                seams.insert(Seam(left: left, right: right))
            }
        }
        return (onScreen, seams)
    }

    private func transportFish(_ index: Int, from id: UUID, now: Double) -> Bool {
        guard !crossings.contains(where: { $0.involves(id) }), !retreats.contains(where: { $0.id == id })
        else { return false }
        let (canvases, seams) = connectionsOnScreen()
        guard let source = canvases[id] else { return false }
        let neighbors = seams.compactMap { seam -> (Seam, UUID, Int32, CGRect)? in
            guard seam.left == id || seam.right == id else { return nil }
            let right = seam.left == id
            let target = right ? seam.right : seam.left
            guard let canvas = canvases[target] else { return nil }
            return (seam, target, right ? 1 : -1, canvas)
        }.sorted { abs($0.3.midY - source.midY) < abs($1.3.midY - source.midY) }
        for (seam, target, side, canvas) in neighbors {
            guard !crossings.contains(where: { $0.involves(target) }), !retreats.contains(where: { $0.id == target })
            else { continue }
            guard let moving = makeCrossing(seam, source: id, target: target, side: side,
                                            from: source, to: canvas, now: now, selectedFish: index) else { continue }
            crossings.append(moving)
            return true
        }
        return false
    }

    private func peerAddress(_ id: UUID) -> String? {
        guard let mac = connections[id]?.radioAddress else { return nil }
        // All QEMU builds report 02:00:00:00:00:01. Use a stable local
        // address so the transfer journal can identify the peer after restart.
        guard guestFrames[id] != nil else { return mac }
        return "06" + id.uuidString.suffix(10).lowercased()
    }

    private func connectRadios(at seams: Set<Seam>, frames: [UUID: CGRect]) {
        var pairs: [Seam: (left: String, right: String, commands: [UUID: String])] = [:]
        typealias Neighbor = (id: UUID, command: String, range: Range<Int>, right: Bool)
        var links: [UUID: [Neighbor]] = [:]
        func available(_ id: UUID, right: Bool) -> Bool {
            guard let existing = links[id]?.first else { return true }
            return connections[id]?.supportsChain == true && existing.right != right && links[id]?.count == 1
        }
        let ordered = seams.sorted {
            let first = radioPairs[$0] != nil, second = radioPairs[$1] != nil
            if first != second { return first }
            return ($0.left.uuidString, $0.right.uuidString) < ($1.left.uuidString, $1.right.uuidString)
        }
        for seam in ordered {
            guard available(seam.left, right: true), available(seam.right, right: false),
                  let a = frames[seam.left], let b = frames[seam.right] else { continue }
            let leftAddress = peerAddress(seam.left)
            let rightAddress = peerAddress(seam.right)
            let bottom = max(a.minY, b.minY)
            let top = min(a.maxY, b.maxY)
            guard top > bottom else { continue }
            func attach(_ commands: [UUID: String]) {
                for (id, other, frame) in [(seam.left, seam.right, a), (seam.right, seam.left, b)] {
                    guard let command = commands[id] else { continue }
                    let start = Int((1000 * (frame.maxY - top) / frame.height).rounded())
                    let end = Int((1000 * (frame.maxY - bottom) / frame.height).rounded())
                    links[id, default: []].append((other, command, start..<end, id == seam.left))
                }
            }
            if let pair = radioPairs[seam], leftAddress == nil || pair.left == leftAddress,
               rightAddress == nil || pair.right == rightAddress {
                pairs[seam] = pair
                attach(pair.commands)
                continue
            }
            guard let left = leftAddress, let right = rightAddress, left != right else { continue }
            let key = (0..<16).map { _ in String(format: "%02x", UInt8.random(in: .min ... .max)) }.joined()
            let center = (top + bottom) / 2
            let rowA = Int((100 * (a.maxY - center) / a.height).rounded())
            let rowB = Int((100 * (b.maxY - center) / b.height).rounded())
            let link = [seam.left: "RADIO_LINK RIGHT \(rowA) \(right) \(key)",
                        seam.right: "RADIO_LINK LEFT \(rowB) \(left) \(key)"]
            pairs[seam] = (left, right, link)
            attach(link)
        }
        radioPairs = pairs
        for (id, connection) in connections {
            let neighbors = links[id] ?? []
            let first = neighbors.first
            let second = neighbors.dropFirst().first
            connection.simulatedPeer = first.flatMap { guestFrames[$0.id] == nil ? nil : connections[$0.id] }
            connection.otherPeer = second.flatMap { guestFrames[$0.id] == nil ? nil : connections[$0.id] }
            connection.updatePortal(first?.command, range: first?.range, other: second?.command, otherRange: second?.range)
        }
    }

    private func checkProximity() {
        let clock = localTime()
        for (id, state) in menus where state.screen == FISH_FISHING || state.clock.hour != clock.hour || state.clock.night != clock.night {
            var menu = state
            menu.clock = clock
            fish_ui_tick(&menu, ProcessInfo.processInfo.systemUptime)
            if menu.fishing.phase == CAST_LANDED && state.fishing.phase != CAST_LANDED {
                storeGuide(menu, id: id)
            }
            menus[id] = menu
        }
        let now = ProcessInfo.processInfo.systemUptime - startedAt
        let (onScreen, seams) = connectionsOnScreen()
        // Keep QEMU out of the legacy local snapshot animation and USB radio pairs.
        let (_, guestSeams) = adjacentWindows(guestFrames.mapValues { ($0, $0) })
        connectRadios(at: seams.union(guestSeams), frames: onScreen.merging(guestFrames) { _, guest in guest })
        var portalsAtSeams: [UUID: [AquariumPortal]] = [:]
        for seam in seams where (menus[seam.left] != nil && menus[seam.right] != nil) || radioPairs[seam] != nil {
            guard let left = onScreen[seam.left], let right = onScreen[seam.right] else { continue }
            let bottom = max(waterBottom(left), waterBottom(right))
            let top = min(left.maxY, right.maxY)
            guard top > bottom else { continue }
            for (id, frame, side) in [(seam.left, left, Int32(1)), (seam.right, right, Int32(-1))] {
                let start = Int32(((frame.maxY - top) / aquariumZoom).rounded(.up))
                let end = Int32(((frame.maxY - bottom) / aquariumZoom).rounded(.down))
                portalsAtSeams[id, default: []].append(AquariumPortal(side: side, top: start, bottom: end))
            }
        }
        for id in Array(portalsAtSeams.keys) {
            portalsAtSeams[id]?.sort { ($0.side, $0.top, $0.bottom) < ($1.side, $1.top, $1.bottom) }
        }
        if portals != portalsAtSeams { portals = portalsAtSeams }
        var pending: [Crossing] = []
        for crossing in crossings {
            let aligned = seams.contains(crossing.seam) &&
                isAligned(onScreen[crossing.source], row: crossing.departure.row, y: crossing.screenY) &&
                isAligned(onScreen[crossing.target], row: crossing.arrival.row, y: crossing.screenY)
            let crossed = !crossing.departure.solo && now >= crossing.departure.center
            if (aligned || crossed) && now < crossing.clearsAt {
                pending.append(crossing)
            } else if aligned || crossed {
                finish(crossing, now: now)
            } else if crossing.departure.solo {
                menus[crossing.source]?.transport_failed_until = startedAt + now + 1.5
            } else {
                let clearance = crossing.clearsAt - crossing.departure.center
                let turnAt = max(now, crossing.departure.center - clearance)
                var departure = crossing.departure
                departure.bounce_at = turnAt
                var returnPassage = departure
                returnPassage.incoming = true
                returnPassage.center = 2 * turnAt - crossing.departure.center
                retreats.append(Retreat(id: crossing.source, genome: crossing.entry.id, departure: departure,
                                        arrival: returnPassage, clearsAt: returnPassage.center + clearance))
            }
        }
        if pending.count != crossings.count { crossings = pending }
        let turning = retreats.filter { $0.clearsAt > now }
        if turning.count != retreats.count {
            for retreat in retreats where retreat.clearsAt <= now {
                arrivals[retreat.id, default: [:]][retreat.genome] = FishArrival(
                    center: retreat.arrival.center, row: retreat.arrival.row, side: retreat.arrival.side, left: 0, width: 0
                )
            }
            retreats = turning
        }

        for seam in seams where menus[seam.left]?.screen == FISH_AQUARIUM &&
                                menus[seam.right]?.screen == FISH_AQUARIUM {
            guard !crossings.contains(where: { $0.departure.solo && ($0.involves(seam.left) || $0.involves(seam.right)) })
            else { continue }
            let moves = [(seam.left, seam.right, Int32(1)), (seam.right, seam.left, Int32(-1))]
            for (source, target, side) in moves {
                guard let a = onScreen[source], let b = onScreen[target] else { continue }
                while let moving = makeCrossing(seam, source: source, target: target, side: side,
                                                from: a, to: b, now: now) {
                    crossings.append(moving)
                }
            }
        }
    }

    private func isAligned(_ frame: CGRect?, row: Double, y: CGFloat) -> Bool {
        guard let frame else { return false }
        return abs(frame.maxY - frame.height * row - y) < 8
    }

    private func finish(_ crossing: Crossing, now: Double) {
        guard let source = snapshots[crossing.source], let target = snapshots[crossing.target] else { return }
        let sourceEntries = Collection.entries(source)
        let targetEntries = Collection.entries(target)
        guard let index = sourceEntries.firstIndex(where: { $0.id == crossing.entry.id }),
              targetEntries.count < Int(FISH_MAX),
              !targetEntries.contains(where: { $0.id == crossing.entry.id }) else { return }

        let updates = [crossing.source: Collection.replacing(source, entry: sourceEntries[index], with: nil),
                       crossing.target: Collection.appending(sourceEntries[index].record, to: target)]
        do {
            try flushTransfer()
            try JSONEncoder().encode(updates).write(to: journal, options: .atomic)
            arrivals[crossing.source]?.removeValue(forKey: crossing.entry.id)
            arrivals[crossing.target, default: [:]][crossing.entry.id] = FishArrival(
                center: crossing.arrival.center, row: crossing.arrival.row, side: crossing.arrival.side, left: 0, width: 0
            )
            snapshots.merge(updates) { _, next in next }
            if var menu = menus[crossing.source] {
                let selectedRemoved = Int(menu.fish) == index
                if index < Int(menu.fish) { menu.fish -= 1 }
                menu.fish = min(menu.fish, Int32(max(0, sourceEntries.count - 2)))
                if menu.screen == FISH_ACTIONS && (crossing.departure.solo || selectedRemoved) {
                    menu.screen = FISH_COLLECTION
                    menu.entered_at = startedAt + now
                }
                menu.direction = 0
                menus[crossing.source] = menu
            }
            try flushTransfer()
        } catch {
            self.error = error.localizedDescription
        }
    }

    private func waterBottom(_ frame: CGRect) -> CGFloat {
        let sand = CGFloat(fish_sand_height(Int32(frame.height / aquariumZoom)))
        return frame.minY + sand * aquariumZoom
    }

    private func freePassageRow(near desired: CGFloat, between bottom: CGFloat, and top: CGFloat,
                                seam: Seam, center: Double, clearance: Double, margin: CGFloat) -> CGFloat? {
        var ranges = [bottom...top]
        for crossing in crossings where crossing.seam == seam && center - clearance <= crossing.clearsAt &&
            center + clearance >= 2 * crossing.departure.center - crossing.clearsAt {
            let gap = crossing.margin + margin
            let lower = crossing.screenY - gap, upper = crossing.screenY + gap
            var available: [ClosedRange<CGFloat>] = []
            for range in ranges {
                if range.lowerBound <= lower {
                    available.append(range.lowerBound...min(range.upperBound, lower))
                }
                if range.upperBound >= upper {
                    available.append(max(range.lowerBound, upper)...range.upperBound)
                }
            }
            ranges = available
        }
        return ranges.map { min($0.upperBound, max($0.lowerBound, desired)) }
            .min { abs($0 - desired) < abs($1 - desired) }
    }

    private func makeCrossing(_ seam: Seam, source: UUID, target: UUID, side: Int32,
                              from a: CGRect, to b: CGRect, now: Double, selectedFish: Int? = nil) -> Crossing? {
        guard let previous = snapshots[source], let current = snapshots[target],
              let sourceDevice = devices.first(where: { $0.id == source }) else { return nil }
        let existing = Collection.entries(current)
        let incoming = crossings.filter { $0.target == target }
        guard existing.count + incoming.count < Int(FISH_MAX), var sourceTank = Collection.decode(previous) else { return nil }
        let occupied = Set(existing.map(\.id) + incoming.map { $0.entry.id })
        let departing = Set(crossings.filter { $0.source == source }.map { $0.entry.id } +
                             retreats.filter { $0.id == source }.map(\.genome))
        let sourcePanel = Device.displays[sourceDevice.panel].1
        let routes = arrivalRoutes(for: source, snapshot: previous)
        _ = arrivalRoutes(for: target, snapshot: current)
        let entries = Collection.entries(previous)
        for (index, entry) in entries.enumerated() where
            (selectedFish == nil || index == selectedFish) && !occupied.contains(entry.id) && !departing.contains(entry.id) {
            guard var fish = Collection.fish(in: entry.record) else { continue }
            if selectedFish == nil, let clock = menus[source]?.clock,
               fish_sleeping(&fish, clock) || (entry.genome[0] == 2 && entry.genome[1] == 21) { continue }
            let margin = CGFloat(fish_passage_margin(&fish) + 1) * aquariumZoom
            let bottom = max(waterBottom(a), waterBottom(b)) + margin
            let top = min(a.maxY, b.maxY) - margin
            guard top >= bottom else { continue }
            let solo = selectedFish != nil
            let clearance = fish_passage_clearance(&fish)
            let wait: Double
            let desired: CGFloat
            var swimY: Int32 = -1
            if solo {
                wait = clearance + 12 / FISH_SWIM_SPEED
                desired = (bottom + top) / 2
            } else {
                wait = routes.withUnsafeBufferPointer {
                    fish_passage_wait(&sourceTank, Int32(index), sourcePanel.width, sourcePanel.height,
                                      side, now, $0.isEmpty ? nil : $0.baseAddress, true, &swimY)
                }
                guard wait >= clearance, wait <= clearance + 1.5 else { continue }
                desired = a.maxY - CGFloat(swimY) * a.height / CGFloat(sourcePanel.height - 1)
            }
            let center = now + wait
            guard let y = freePassageRow(near: desired, between: bottom, and: top,
                                        seam: seam, center: center, clearance: clearance, margin: margin),
                  solo || abs(y - desired) <= min(8, 2 + 6 * (wait - clearance)) * aquariumZoom else { continue }
            let departure = FishPassage(index: Int32(index), side: side, incoming: false,
                                        center: center, row: (a.maxY - y) / a.height, solo: solo, start: now, start_y: -1,
                                        bounce_at: 0)
            let arrival = FishPassage(index: Int32(existing.count), side: -side, incoming: true,
                                      center: center, row: (b.maxY - y) / b.height, solo: solo, start: now, start_y: -1,
                                      bounce_at: 0)
            return Crossing(seam: seam, screenY: y, source: source, target: target,
                            entry: entry, departure: departure, arrival: arrival, clearsAt: center + clearance,
                            margin: margin)
        }
        return nil
    }
}
