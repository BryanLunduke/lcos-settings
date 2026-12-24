// SPDX-License-Identifier: GPL-3.0-or-later

#include "logic/process_io.hpp"

#include <fcntl.h>
#include <signal.h>
#include <sys/wait.h>
#include <unistd.h>

#include <cerrno>
#include <cstring>

namespace lcos {

pid_t waitpid_retry(pid_t pid, int* status, int options) {
  while (true) {
    const pid_t got = ::waitpid(pid, status, options);
    if (got < 0 && errno == EINTR) {
      continue;
    }
    return got;
  }
}

CaptureResult capture_command(const std::vector<std::string>& args, std::size_t max_bytes) {
  CaptureResult result;
  if (args.empty()) {
    return result;
  }
  int pipes[2] = {-1, -1};
  if (pipe(pipes) != 0) {
    return result;
  }
  const pid_t pid = fork();
  if (pid < 0) {
    ::close(pipes[0]);
    ::close(pipes[1]);
    return result;
  }
  if (pid == 0) {
    ::dup2(pipes[1], STDOUT_FILENO);
    ::close(pipes[0]);
    ::close(pipes[1]);
    std::vector<char*> argv;
    argv.reserve(args.size() + 1);
    for (const auto& arg : args) {
      argv.push_back(const_cast<char*>(arg.c_str()));
    }
    argv.push_back(nullptr);
    ::execvp(argv[0], argv.data());
    _exit(127);
  }
  ::close(pipes[1]);
  char buffer[512];
  bool read_ok = true;
  while (true) {
    const ssize_t n = ::read(pipes[0], buffer, sizeof(buffer));
    if (n > 0) {
      if (result.output.size() + static_cast<std::size_t>(n) > max_bytes) {
        read_ok = false;
        break;
      }
      result.output.append(buffer, buffer + n);
      continue;
    }
    if (n < 0 && errno == EINTR) {
      continue;
    }
    if (n < 0) {
      read_ok = false;
    }
    break;
  }
  ::close(pipes[0]);
  if (!read_ok) {
    ::kill(pid, SIGTERM);
  }
  int status = 0;
  const pid_t waited = waitpid_retry(pid, &status, 0);
  result.ok = read_ok && waited == pid && WIFEXITED(status) && WEXITSTATUS(status) == 0;
  if (!result.ok) {
    result.output.clear();
  }
  return result;
}

}  // namespace lcos
