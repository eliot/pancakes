cmake_minimum_required(VERSION 3.16)
project(pancakes LANGUAGES C CXX)

set(CMAKE_CXX_STANDARD 17)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_CXX_EXTENSIONS OFF)
set(CMAKE_C_STANDARD 11)

if(NOT CMAKE_BUILD_TYPE)
    set(CMAKE_BUILD_TYPE Release)
endif()

if(CMAKE_CXX_COMPILER_ID MATCHES "GNU|Clang|AppleClang")
    add_compile_options(-Wall -Wextra -Wno-unused-parameter -Wno-unused-function)
endif()

# ---------------------------------------------------------------------------
# Core library — shared by every platform.
# ---------------------------------------------------------------------------
set(CORE_SOURCES
    src/c_api/pancakes_c.cpp
    src/db/connection_manager.cpp
    src/db/sql_lexer.cpp
    src/db/drivers/sqlite_driver.cpp
    src/util/json.cpp
    src/util/log.cpp
    src/util/paths.cpp
    src/util/string_util.cpp
)

# ---------------------------------------------------------------------------
# SQLite (vendored amalgamation if present, otherwise system).
# ---------------------------------------------------------------------------
set(SQLITE_VENDORED "${CMAKE_SOURCE_DIR}/third_party/sqlite/sqlite3.c")
if(EXISTS "${SQLITE_VENDORED}")
    add_library(sqlite3_static STATIC third_party/sqlite/sqlite3.c)
    target_include_directories(sqlite3_static PUBLIC third_party/sqlite)
    target_compile_definitions(sqlite3_static PRIVATE
        SQLITE_THREADSAFE=1 SQLITE_ENABLE_FTS5=1 SQLITE_ENABLE_JSON1=1)
    if(UNIX)
        target_link_libraries(sqlite3_static PUBLIC ${CMAKE_DL_LIBS})
    endif()
    set(SQLITE_LIB sqlite3_static)
    set(PANCAKES_HAS_SQLITE 1)
else()
    find_package(SQLite3)
    if(SQLite3_FOUND)
        set(SQLITE_LIB SQLite::SQLite3)
        set(PANCAKES_HAS_SQLITE 1)
    else()
        set(PANCAKES_HAS_SQLITE 0)
    endif()
endif()

add_library(pancakes_core STATIC ${CORE_SOURCES})
target_include_directories(pancakes_core
    PUBLIC src/c_api/include
    PRIVATE src
)
if(PANCAKES_HAS_SQLITE)
    target_compile_definitions(pancakes_core PRIVATE PANCAKES_HAS_SQLITE=1)
    target_link_libraries(pancakes_core PRIVATE ${SQLITE_LIB})
endif()

# ---------------------------------------------------------------------------
# Native UI executable — Win32 and X11 only.
#
# On macOS the UI is a SwiftUI app built via Swift Package Manager
# (see Package.swift). CMake on macOS just produces the static core library
# so it can be linked from anywhere.
# ---------------------------------------------------------------------------
if(NOT APPLE)
    set(UI_SOURCES
        src/main.cpp
        src/app.cpp
        src/platform/platform_common.cpp
        src/ui/main_window.cpp
        src/ui/widget.cpp
        src/ui/tree_view.cpp
        src/ui/text_edit.cpp
        src/ui/results_grid.cpp
        src/ui/connection_dialog.cpp
        src/ui/menu_bar.cpp
        src/ui/splitter.cpp
        src/ui/button.cpp
        src/ui/tab_view.cpp
        src/ui/scrollbar.cpp
        src/ui/dialog.cpp
        src/ui/text_input.cpp
        src/ui/dropdown.cpp
    )

    set(PLATFORM_SOURCES "")
    set(PLATFORM_LIBS "")

    if(WIN32)
        set(PANCAKES_PLATFORM "win32")
        list(APPEND PLATFORM_SOURCES src/platform/win32/platform_win32.cpp)
        list(APPEND PLATFORM_LIBS gdi32 user32 shell32 comdlg32 ole32 uxtheme dwmapi)
    elseif(UNIX)
        set(PANCAKES_PLATFORM "x11")
        list(APPEND PLATFORM_SOURCES src/platform/x11/platform_x11.cpp)
        find_package(X11 REQUIRED)
        find_package(Freetype REQUIRED)
        find_package(Threads REQUIRED)
        list(APPEND PLATFORM_LIBS
            ${X11_LIBRARIES} ${FREETYPE_LIBRARIES} Threads::Threads)
        if(X11_Xft_FOUND)
            list(APPEND PLATFORM_LIBS ${X11_Xft_LIB})
        endif()
        include_directories(${X11_INCLUDE_DIR} ${FREETYPE_INCLUDE_DIRS})
    endif()

    message(STATUS "Pancakes platform: ${PANCAKES_PLATFORM}")

    add_executable(pancakes ${UI_SOURCES} ${PLATFORM_SOURCES})
    target_include_directories(pancakes PRIVATE src)
    target_link_libraries(pancakes PRIVATE pancakes_core ${PLATFORM_LIBS})
    if(PANCAKES_HAS_SQLITE)
        target_compile_definitions(pancakes PRIVATE PANCAKES_HAS_SQLITE=1)
    endif()
    if(WIN32)
        set_target_properties(pancakes PROPERTIES WIN32_EXECUTABLE TRUE)
    endif()
    install(TARGETS pancakes RUNTIME DESTINATION bin)
else()
    message(STATUS "macOS detected: build the SwiftUI app via 'swift build' (see Package.swift). "
                   "CMake here builds only the C++ core static library.")
endif()
