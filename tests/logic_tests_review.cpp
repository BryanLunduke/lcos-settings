// SPDX-License-Identifier: GPL-3.0-or-later
// Fixes from the 2026-12-06 review of Command Center 1.1.0-5.

#include "logic/page_ids.hpp"

#include <iostream>
#include <string>
#include <vector>

namespace {

int failures = 0;

void expect(bool condition, const char* file, int line, const char* text) {
  if (!condition) {
    std::cerr << file << ":" << line << "  " << text << "\n";
    ++failures;
  }
}

#define EXPECT(cond) expect((cond), __FILE__, __LINE__, #cond)

// CODE-REVIEW #27 (lcos-settings part): nm-connection-editor --edit=UUID
// is redirected to --page=network --connection=UUID.
void test_connection_argument() {
  auto line = lcos::parse_command_line({"lcos-settings", "--page=network", "--connection=abc-123"});
  EXPECT(line.page == "network");
  EXPECT(line.connection == "abc-123");
  line = lcos::parse_command_line({"lcos-settings", "--connection", "def-456", "--page", "network"});
  EXPECT(line.page == "network");
  EXPECT(line.connection == "def-456");
  line = lcos::parse_command_line({"lcos-settings", "--connection=ghi"});
  EXPECT(line.page == "network");
  EXPECT(line.connection == "ghi");
  line = lcos::parse_command_line({"lcos-settings", "--connection"});
  EXPECT(line.connection.empty());
  line = lcos::parse_command_line({"lcos-settings", "--page=sound"});
  EXPECT(line.connection.empty());
  EXPECT(line.page == "sound");
}

}  // namespace

int run_review_logic_tests() {
  failures = 0;
  test_connection_argument();
  return failures;
}
