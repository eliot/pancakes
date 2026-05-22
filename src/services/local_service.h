// Helpers shared by every "Pancakes-managed local service" implementation
// (Postgres, MySQL, Valkey, MongoDB, Cassandra). Each service then has its
// own thin class for its specific init/start/stop commands.
#pragma once

#include <initializer_list>
#include <string>
#include <vector>

namespace pancakes::services {

// $HOME (or the user's home from passwd, or /tmp as a last resort).
std::string home_dir();

// "<HOME>/Library/Application Support/Pancakes/<subdir>", created if missing.
std::string data_dir_for(const std::string& subdir);

// Returns the first existing path in `candidates` whose `must_exist_inside`
// child also exists. Empty string if nothing matches. Used to pick a Homebrew
// or vendor install dir from a list of "/opt/homebrew/opt/foo/bin" candidates.
std::string find_first_existing_dir(
    std::initializer_list<const char*> candidates,
    const std::string& must_exist_inside);

// `command -v <name>`. Returns the parent dir of the resolved path, or "".
std::string find_on_path(const std::string& name);

// Run a shell command, capture combined stdout+stderr into `output`. Returns
// the child's exit status (or -1 on spawn failure).
int run_capture(const std::string& cmd, std::string& output);

// Read a numeric pid from `path`. Returns 0 on missing/empty/zero.
int read_pid_file(const std::string& path);

// kill(pid, 0) — true if a process with that pid exists and we have signal
// permission. Used to validate stale pid files.
bool is_pid_alive(int pid);

// Last `max_bytes` of `path`, or empty string.
std::string tail_file(const std::string& path, size_t max_bytes = 4096);

// Convenience: trim trailing whitespace/CR/LF.
std::string trim_trailing_ws(std::string s);

// Returns true if a TCP socket can be bound to 127.0.0.1:port. False if the
// port is already in use or any other error.
bool tcp_port_available(int port);

// Find the first free TCP port at or above `base`, scanning up to
// `base + max_offset`. Returns the chosen port, or `base` if every port in
// range was busy (best-effort; caller still has to handle bind failure).
int pick_free_port(int base, int max_offset = 200);

// Persist the chosen port for a service to a small text file inside its data
// directory so subsequent app runs can reuse the same port.
int  read_chosen_port(const std::string& data_dir);
void write_chosen_port(const std::string& data_dir, int port);

}  // namespace pancakes::services
