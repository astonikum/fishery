// swift-tools-version: 5.9
import PackageDescription

let package = Package(
    name: "Fishery",
    platforms: [.macOS(.v14)],
    products: [.executable(name: "Fishery", targets: ["Fishery"])],
    targets: [
        .target(name: "FishCore"),
        .executableTarget(name: "Fishery", dependencies: ["FishCore"])
    ]
)
