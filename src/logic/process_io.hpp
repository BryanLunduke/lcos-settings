// SPDX-License-Identifier: GPL-3.0-or-later
#ifndef LCOS_LOGIC_PROCESS_IO_HPP
#define LCOS_LOGIC_PROCESS_IO_HPP

#include <sys/types.h>

#include <string>
#include <vector>

namespace lcos {

// waitpid that retries EINTR. Returns the pid, 0 for WNOHANG with no child,
// or -1 on a hard error.
pid_t waitpid_retry(pid_t pid, int* status, int options);

// Reads a child's stdout. Retries EINTR, fails on a hard read error, and
// refuses more than max_bytes of output so a runaway command cannot grow
// without bound. The child is always reaped.
struct CaptureResult {
  bool ok = false;
  std::string output;
};

CaptureResult capture_command(const std::vector<std::string>& args,
                              std::size_t max_bytes = 1024 * 1024);

}  // namespace lcos

#endif
