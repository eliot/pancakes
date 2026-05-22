#include "local_service.h"

#include "../util/paths.h"

#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <netinet/in.h>
#include <pwd.h>
#include <signal.h>
#include <sys/socket.h>
#include <sys/wait.h>
#include <unistd.h>

namespace pancakes::services {

namespace fs = std::filesystem;

std::string home_dir() {
    if (const char* h = std::getenv("HOME"); h && *h) return h;
    if (struct passwd* pw = getpwuid(getuid())) return pw->pw_dir;
    return "/tmp";
}

std::string data_dir_for(const std::string& subdir) {
    std::string dir = home_dir() +
        "/Library/Application Support/Pancakes/" + subdir;
    paths::ensure_dir(dir);
    return dir;
}

std::string find_first_existing_dir(
    std::initializer_list<const char*> candidates,
    const std::string& must_exist_inside) {
    std::error_code ec;
    for (const char* c : candidates) {
        fs::path d = c;
        if (fs::exists(d / must_exist_inside, ec)) return d.string();
    }
    return "";
}

std::string find_on_path(const std::string& name) {
    std::string out;
    int rc = run_capture("command -v " + name, out);
    if (rc != 0) return "";
    out = trim_trailing_ws(std::move(out));
    if (out.empty()) return "";
    return fs::path(out).parent_path().string();
}

int run_capture(const std::string& cmd, std::string& output) {
    output.clear();
    std::string full = cmd + " 2>&1";
    FILE* f = popen(full.c_str(), "r");
    if (!f) return -1;
    char buf[4096];
    size_t n;
    while ((n = std::fread(buf, 1, sizeof(buf), f)) > 0) {
        output.append(buf, n);
    }
    int rc = pclose(f);
    if (rc == -1) return -1;
    return WIFEXITED(rc) ? WEXITSTATUS(rc) : -1;
}

int read_pid_file(const std::string& path) {
    std::ifstream in(path);
    if (!in) return 0;
    int pid = 0;
    in >> pid;
    return pid > 0 ? pid : 0;
}

bool is_pid_alive(int pid) {
    if (pid <= 0) return false;
    return kill(pid, 0) == 0;
}

std::string tail_file(const std::string& path, size_t max_bytes) {
    std::ifstream in(path, std::ios::binary | std::ios::ate);
    if (!in) return {};
    std::streamsize size = in.tellg();
    if (size <= 0) return {};
    std::streamsize start = (std::streamsize)max_bytes >= size
                              ? 0 : size - (std::streamsize)max_bytes;
    in.seekg(start);
    std::string out((size_t)(size - start), '\0');
    in.read(out.data(), size - start);
    return out;
}

std::string trim_trailing_ws(std::string s) {
    while (!s.empty() && (s.back() == '\n' || s.back() == '\r' ||
                          s.back() == ' '  || s.back() == '\t')) {
        s.pop_back();
    }
    return s;
}

bool tcp_port_available(int port) {
    if (port <= 0 || port > 65535) return false;
    int s = socket(AF_INET, SOCK_STREAM, 0);
    if (s < 0) return false;
    int yes = 1;
    setsockopt(s, SOL_SOCKET, SO_REUSEADDR, &yes, sizeof(yes));
    sockaddr_in a{};
    a.sin_family = AF_INET;
    a.sin_port = htons((uint16_t)port);
    a.sin_addr.s_addr = htonl(INADDR_LOOPBACK);
    int rc = ::bind(s, reinterpret_cast<sockaddr*>(&a), sizeof(a));
    ::close(s);
    return rc == 0;
}

int pick_free_port(int base, int max_offset) {
    for (int off = 0; off <= max_offset; ++off) {
        int p = base + off;
        if (tcp_port_available(p)) return p;
    }
    // Every port in the scan range is busy. Return the base anyway and let
    // the caller surface the bind error from the actual server start.
    return base;
}

int read_chosen_port(const std::string& data_dir) {
    std::ifstream in(data_dir + "/pancakes_port.txt");
    if (!in) return 0;
    int p = 0;
    in >> p;
    return p > 0 ? p : 0;
}

void write_chosen_port(const std::string& data_dir, int port) {
    std::ofstream out(data_dir + "/pancakes_port.txt");
    if (!out) return;
    out << port << "\n";
}

}  // namespace pancakes::services
