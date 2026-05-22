// swift-tools-version:6.0
import PackageDescription

// Pancakes — SwiftUI macOS app on top of the C++ core.
//
// The C++ core lives under `src/` and is exposed via a thin C ABI
// (`src/c_api/include/pancakes_c.h`). The Swift target imports that header
// through the `PancakesCore` C target. Build with:
//
//     swift build -c release
//     swift run Pancakes

let package = Package(
    name: "Pancakes",
    platforms: [.macOS(.v15)],
    targets: [
        .target(
            name: "PancakesCore",
            path: ".",
            exclude: [
                "src/main.cpp",
                "src/app.cpp",
                "src/app.h",
                "src/platform",
                "src/ui",
                "third_party/duckdb/duckdb.hpp",
                "third_party/duckdb/duckdb_extension.h",
                "Package.swift",
                "CMakeLists.txt",
                "Sources",
                "build",
                "scripts",
                "resources",
            ],
            sources: [
                "src/c_api/pancakes_c.cpp",
                "src/db/connection_manager.cpp",
                "src/db/sql_lexer.cpp",
                "src/db/drivers/sqlite_driver.cpp",
                "src/db/drivers/postgres_driver.cpp",
                "src/db/drivers/mysql_driver.cpp",
                "src/db/drivers/duckdb_driver.cpp",
                "src/services/local_service.cpp",
                "src/services/local_pg.cpp",
                "src/services/local_mysql.cpp",
                "src/services/local_valkey.cpp",
                "src/services/local_mongo.cpp",
                "src/services/local_cassandra.cpp",
                "src/util/json.cpp",
                "src/util/log.cpp",
                "src/util/paths.cpp",
                "src/util/string_util.cpp",
                "third_party/duckdb/duckdb.cpp",
            ],
            publicHeadersPath: "src/c_api/include",
            cxxSettings: [
                .define("PANCAKES_HAS_SQLITE",   to: "1"),
                .define("PANCAKES_HAS_POSTGRES", to: "1"),
                .define("PANCAKES_HAS_MYSQL",    to: "1"),
                .define("PANCAKES_HAS_DUCKDB",   to: "1"),
                .headerSearchPath("src"),
                .headerSearchPath("third_party/duckdb"),
                // Homebrew's libpq / mariadb-connector-c headers aren't on
                // the default clang search path. We add both Apple-Silicon
                // and Intel prefixes; missing-path warnings are harmless.
                .unsafeFlags([
                    "-I/opt/homebrew/opt/libpq/include",
                    "-I/usr/local/opt/libpq/include",
                    "-I/opt/homebrew/opt/mariadb-connector-c/include",
                    "-I/opt/homebrew/opt/mariadb-connector-c/include/mariadb",
                    "-I/usr/local/opt/mariadb-connector-c/include",
                    "-I/usr/local/opt/mariadb-connector-c/include/mariadb",
                ]),
            ],
            linkerSettings: [
                .linkedLibrary("sqlite3"),
                .linkedLibrary("pq"),
                .linkedLibrary("mariadb"),
                .unsafeFlags([
                    "-L/opt/homebrew/opt/libpq/lib",
                    "-L/usr/local/opt/libpq/lib",
                    "-L/opt/homebrew/opt/mariadb-connector-c/lib",
                    "-L/usr/local/opt/mariadb-connector-c/lib",
                ]),
            ]
        ),
        .executableTarget(
            name: "Pancakes",
            dependencies: ["PancakesCore"],
            path: "Sources/Pancakes",
            // Info.plist is consumed by scripts/build_app.sh when assembling
            // the .app bundle, not by SwiftPM itself.
            exclude: ["Info.plist"],
            swiftSettings: [
                .unsafeFlags(["-parse-as-library"]),
            ]
        ),
    ],
    cxxLanguageStandard: .cxx17
)
