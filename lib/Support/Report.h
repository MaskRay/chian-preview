//===- Report.h - Output of -stats and -time --------------------*- C++ -*-===//
#pragma once

#include <string>
#include <string_view>

namespace lamvil {
// Lines "<input> <kind> <name> <value>" with tabs between the fields.
class Report {
  std::string input, path, text;

public:
  // `path`: the file to append to; stderr if it is empty.
  Report(std::string_view input, std::string_view path) : input(input), path(path) {}
  Report(const Report &) = delete;
  // Writes all lines at once, as other processes append to the same file.
  ~Report();
  void add(std::string_view kind, std::string_view name, std::string_view value);
  void addTime(std::string_view phase, double ms);
};

// The time that this process has used the CPU.
double cpuTimeMs();
} // namespace lamvil
