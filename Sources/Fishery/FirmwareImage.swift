import CryptoKit
import Foundation

struct FirmwareError: LocalizedError {
    let errorDescription: String?
    init(_ message: String) { errorDescription = message }
}

struct FirmwareImage {
    static let buildRoot = Bundle.main.bundleURL.deletingLastPathComponent()
    static let projectRepository = "https://github.com/Astonikum/fishery"
    static let builtInVersion = "0.9.0"
    static let maxBytes = 16 * 1024 * 1024
    let name: String
    let data: Data
    let versions: [AppVersion]

    struct AppVersion: Identifiable {
        let offset: Int
        let value: String
        var id: Int { offset }
    }

    static func localBuildDirectory(panel: Int, dev: Bool = false) -> URL? {
        let profiles = [240, 135, 172]
        guard profiles.indices.contains(panel) else { return nil }
        return buildRoot.appendingPathComponent("firmware-\(profiles[panel])" + (dev ? "-dev" : ""))
    }

    init(file: URL, name: String? = nil) throws {
        let values = try file.resourceValues(forKeys: [.fileSizeKey, .isRegularFileKey])
        guard values.isRegularFile == true, let size = values.fileSize, (1...Self.maxBytes).contains(size) else {
            throw FirmwareError("Choose a nonempty BIN file up to 16 MiB.")
        }
        self.name = name ?? file.lastPathComponent
        data = try Data(contentsOf: file)
        guard (1...Self.maxBytes).contains(data.count) else { throw FirmwareError("Invalid image size.") }
        versions = Self.appVersions(in: data)
    }

    private static func appVersions(in data: Data) -> [AppVersion] {
        data.withUnsafeBytes { (bytes: UnsafeRawBufferPointer) in
            func appVersion(at offset: Int) -> AppVersion? {
                // ESP-IDF places esp_app_desc_t at the start of the first segment.
                let descriptor = offset + 24 + 8
                guard descriptor + 256 <= bytes.count, bytes[offset] == 0xe9,
                      (1...16).contains(bytes[offset + 1]),
                      bytes[descriptor..<(descriptor + 4)].elementsEqual([0x32, 0x54, 0xcd, 0xab])
                else { return nil }

                let segmentLength = Int(UInt32(littleEndian: bytes.loadUnaligned(fromByteOffset: offset + 28, as: UInt32.self)))
                guard segmentLength >= 256, segmentLength <= bytes.count - descriptor else { return nil }
                let field = bytes[(descriptor + 16)..<(descriptor + 48)]
                guard let end = field.firstIndex(of: 0), end > field.startIndex,
                      field[..<end].allSatisfy({ $0 >= 32 && $0 != 127 }),
                      let value = String(bytes: field[..<end], encoding: .utf8) else { return nil }
                return AppVersion(offset: offset, value: value)
            }

            if let application = appVersion(at: 0) { return [application] }
            // ESP32 app partitions in a merged flash image are 64 KiB aligned.
            return stride(from: 0x10000, to: bytes.count, by: 0x10000).compactMap { appVersion(at: $0) }
        }
    }

    func validate(offset: Int, capacity: Int, application: Bool) throws {
        guard offset >= 0, offset % 4096 == 0, offset <= capacity, data.count <= capacity - offset else {
            throw FirmwareError("Use a 4 KiB aligned address and an image that fits in flash.")
        }
        if application && (offset == 0 || data.first != 0xe9) {
            throw FirmwareError("An ESP32 application starts with 0xE9 and needs a nonzero flash address.")
        }
    }

    struct Asset: Decodable, Identifiable {
        let name: String
        let browser_download_url: URL
        let digest: String?
        var id: URL { browser_download_url }
    }

    private struct Release: Decodable {
        let assets: [Asset]
        let tag_name: String
    }

    private static func release(at api: URL) async throws -> Release {
        let (data, response) = try await URLSession.shared.data(from: api)
        try check(response)
        return try JSONDecoder().decode(Release.self, from: data)
    }

    static func latestProjectVersion() async throws -> String {
        let api = URL(string: "https://api.github.com/repos/Astonikum/fishery/releases/latest")!
        let tag = try await release(at: api).tag_name
        return tag.hasPrefix("v") ? String(tag.dropFirst()) : tag
    }

    static func assets(from input: String) async throws -> [Asset] {
        let clean = input.trimmingCharacters(in: .whitespacesAndNewlines)
        guard let url = URL(string: clean), url.scheme == "https", url.user == nil,
              let host = url.host, ["github.com", "raw.githubusercontent.com"].contains(host) else {
            throw FirmwareError("Paste an HTTPS link to a public GitHub repository, release or BIN.")
        }
        var parts = url.pathComponents.dropFirst().filter { $0 != "/" }
        if url.pathExtension.lowercased() == "bin" {
            let download: URL
            if host == "github.com", parts.count > 4, parts[2] == "blob" {
                parts.remove(at: 2)
                download = parts.reduce(URL(string: "https://raw.githubusercontent.com")!) {
                    $0.appendingPathComponent($1)
                }
            } else if host == "raw.githubusercontent.com" || (parts.count >= 6 && parts[2] == "releases") {
                download = url
            } else {
                throw FirmwareError("Use a GitHub release asset or raw BIN link.")
            }
            return [Asset(name: url.lastPathComponent, browser_download_url: download, digest: nil)]
        }
        guard host == "github.com", parts.count >= 2 else { throw FirmwareError("Include the repository owner and name.") }
        var api = URL(string: "https://api.github.com/repos")!
        for part in parts.prefix(2) { api.appendPathComponent(part) }
        api.appendPathComponent("releases")
        if parts.count >= 5, parts[2] == "releases", parts[3] == "tag" {
            api.appendPathComponent("tags")
            api.appendPathComponent(parts.dropFirst(4).joined(separator: "/"))
        } else if parts.count == 2 || parts.dropFirst(2).elementsEqual(["releases", "latest"]) {
            api.appendPathComponent("latest")
        } else {
            throw FirmwareError("Use a repository URL or a tagged GitHub release.")
        }
        let assets = try await release(at: api).assets.filter {
            $0.name.lowercased().hasSuffix(".bin") && $0.browser_download_url.host == "github.com"
        }
        guard !assets.isEmpty else { throw FirmwareError("The release has no BIN assets.") }
        return assets
    }

    static func download(_ asset: Asset) async throws -> FirmwareImage {
        let (file, response) = try await URLSession.shared.download(from: asset.browser_download_url)
        defer { try? FileManager.default.removeItem(at: file) }
        try check(response)
        let image = try FirmwareImage(file: file, name: asset.name)
        if let digest = asset.digest, digest.hasPrefix("sha256:") {
            let actual = SHA256.hash(data: image.data).map { String(format: "%02x", $0) }.joined()
            guard digest == "sha256:" + actual else { throw FirmwareError("The BIN checksum differs from GitHub.") }
        }
        return image
    }

    private static func check(_ response: URLResponse) throws {
        guard let http = response as? HTTPURLResponse, http.url?.scheme == "https" else {
            throw FirmwareError("GitHub did not return a secure HTTP response.")
        }
        guard http.statusCode == 200 else { throw FirmwareError("GitHub returned HTTP \(http.statusCode).") }
    }
}
