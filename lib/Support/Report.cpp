//===- Report.cpp - Output of -stats and -time ----------------------------===//
#include "Support/Report.h"
#include <cstdio>
#include <ctime>
#include <fcntl.h>
#include <unistd.h>

namespace lamvil {
Report::~Report() {
  if (text.empty())
    return;
  int fd = path.empty() ? STDERR_FILENO : open(path.c_str(), O_WRONLY | O_APPEND | O_CREAT | O_CLOEXEC, 0666);
  if (fd < 0 || write(fd, text.data(), text.size()) != ssize_t(text.size()))
    perror("lamvil: cannot write the report");
  if (!path.empty() && fd >= 0)
    close(fd);
}

void Report::add(std::string_view kind, std::string_view name, std::string_view value) {
  for (std::string_view field : {std::string_view(input), kind, name})
    text.append(field) += '\t';
  text.append(value) += '\n';
}

void Report::addTime(std::string_view phase, double ms) {
  char value[32];
  snprintf(value, sizeof(value), "%.2f", ms);
  add("time", phase, value);
}

double cpuTimeMs() {
  timespec t;
  clock_gettime(CLOCK_PROCESS_CPUTIME_ID, &t);
  return t.tv_sec * 1e3 + t.tv_nsec / 1e6;
}
} // namespace lamvil
