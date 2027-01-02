//===- SourceManager.cpp - The files of a translation unit ----------------===//
#include "Lex/SourceManager.h"
#include <fcntl.h>
#include <sys/stat.h>
#include <unistd.h>

using namespace lamvil;

// The lexer reads up to 16 bytes at a time.
constexpr size_t padding = 16;

namespace lamvil {
std::string remapPath(const PrefixMap &map, std::string_view path) {
  for (const auto &[from, to] : map)
    if (path.starts_with(from))
      return to + std::string(path.substr(from.size()));
  return std::string(path);
}

uint32_t ignorableErrors(std::string_view name, const LangOptions &lang) {
  static constexpr uint32_t Implicit = ImplicitFunctions | ImplicitInts;
  static constexpr std::pair<std::string_view, uint32_t> names[] = {
      {"all", ChainedComparisons | Implicit},
      {"c++11-narrowing", NarrowingConversions},
      {"everything", ~0u},
      {"implicit", Implicit},
      {"implicit-function-declaration", ImplicitFunctions},
      {"implicit-int", ImplicitInts},
      {"incompatible-function-pointer-types", IncompatibleFunctions},
      {"incompatible-pointer-types", IncompatiblePointers | IncompatibleFunctions},
      {"int-conversion", IntConversions},
      {"most", Implicit},
      {"narrowing", NarrowingConversions},
      {"parentheses", ChainedComparisons},
      {"register", RegisterVariables},
  };
  const auto *const it = std::ranges::find(names, name, &std::pair<std::string_view, uint32_t>::first);
  if (it == std::end(names))
    return 0;
  // Since C23 there is nothing implicit in C.
  return lang.isCXX() || lang.standard == LangOptions::C23 ? it->second & ~Implicit : it->second;
}
} // namespace lamvil

SourceText *SourceManager::open(const std::string &path) {
  auto [it, is_new] = files_by_path.try_emplace(path, nullptr);
  if (!is_new)
    return it->second;
  const std::string directory = path.substr(0, path.rfind('/') + 1);
  const auto known = directories.find(directory);
  if (known != directories.end() && !known->second)
    return nullptr;
  int fd = path == "-" ? 0 : ::open(path.c_str(), O_RDONLY | O_CLOEXEC);
  if (fd < 0) {
    if (known == directories.end() && !directory.empty())
      directories[directory] = !access(directory.c_str(), F_OK);
    return nullptr;
  }
  struct stat st;
  std::string pipe;
  if (fstat(fd, &st) || S_ISDIR(st.st_mode)) {
    if (fd)
      close(fd);
    return nullptr;
  }
  if (S_ISREG(st.st_mode))
    if (SourceText *&same = files_by_inode[{st.st_dev, st.st_ino}]) {
      close(fd);
      return files_by_path[path] = same;
    }
  size_t size = 0;
  std::unique_ptr<char[]> text;
  if (S_ISREG(st.st_mode)) {
    text.reset(new char[st.st_size + padding]);
    for (ssize_t n; size < size_t(st.st_size) && (n = read(fd, text.get() + size, st.st_size - size)) > 0;)
      size += n;
  } else {
    char buffer[1 << 14];
    for (ssize_t n; (n = read(fd, buffer, sizeof(buffer))) > 0;)
      pipe.append(buffer, n);
    size = pipe.size();
    text.reset(new char[size + padding]);
    memcpy(text.get(), pipe.data(), size);
  }
  if (fd)
    close(fd);
  memset(text.get() + size, 0, padding);
  files.push_back(
      {path == "-" ? "<stdin>" : path, text.get(), text.get() + size, nullptr, false, false, ~0u, false, {}});
  texts.push_back(std::move(text));
  files_by_inode[{st.st_dev, st.st_ino}] = &files.back();
  return it->second = &files.back();
}

SourceText *SourceManager::addText(std::string name, std::string_view s) {
  std::unique_ptr<char[]> text(new char[s.size() + padding]());
  memcpy(text.get(), s.data(), s.size());
  files.push_back({std::move(name), text.get(), text.get() + s.size(), nullptr, false, false, ~0u, false, {}});
  texts.push_back(std::move(text));
  return &files.back();
}

void SourceManager::remap(const std::string &path, std::string_view text) {
  SourceText *const file = files_by_path[path] = addText(path, text);
  if (struct stat st; !stat(path.c_str(), &st))
    files_by_inode[{st.st_dev, st.st_ino}] = file;
}

SourceLoc SourceManager::enter(SourceText *file, SourceLoc included_at) {
  SourceLoc begin = next;
  entries.push_back({begin, file, included_at, {}, {}});
  next += file->end - file->begin + 1;
  return begin;
}

std::vector<const SourceText *> SourceManager::entered() const {
  std::vector<const SourceText *> result;
  for (const Entry &e : entries)
    if (!e.file->path.starts_with('<') && std::find(result.begin(), result.end(), e.file) == result.end())
      result.push_back(e.file);
  return result;
}

const SourceManager::Entry &SourceManager::entryOf(SourceLoc loc) const {
  auto it =
      std::upper_bound(entries.begin(), entries.end(), loc, [](SourceLoc l, const Entry &e) { return l < e.begin; });
  assert(it != entries.begin());
  return it[-1];
}

uint32_t SourceManager::lineOf(SourceText &file, uint32_t offset) {
  if (file.lines.empty()) {
    file.lines.push_back(0);
    for (const char *p = file.begin; (p = static_cast<const char *>(memchr(p, '\n', file.end - p)));)
      file.lines.push_back(++p - file.begin);
  }
  // Most locations are on the line of the one before or on one of the next.
  auto it = file.lines.begin() + file.last_line - 1, end = file.lines.end();
  const auto near_end = end - it > 4 ? it + 4 : end;
  if (offset < *it || (near_end != end && *near_end <= offset))
    it = std::upper_bound(file.lines.begin(), end, offset);
  else
    while (it != end && *it <= offset)
      ++it;
  return file.last_line = it - file.lines.begin();
}

void SourceManager::changeLine(SourceLoc loc, uint32_t line, std::string_view file, bool is_system) {
  auto &changes = const_cast<Entry &>(entryOf(loc)).changes;
  if (file.empty() && !changes.empty())
    file = changes.back().file;
  changes.push_back({loc, line, is_system, file});
}

uint32_t SourceManager::ignoredErrors(SourceLoc loc) const {
  while (changes_ignored_errors && loc) {
    const Entry &e = entryOf(loc);
    const auto it = std::ranges::upper_bound(e.ignored_errors, loc, {}, &std::pair<SourceLoc, uint32_t>::first);
    if (it != e.ignored_errors.begin())
      return it[-1].second;
    loc = e.included_at;
  }
  return ignored_errors;
}

void SourceManager::setIgnoredErrors(SourceLoc loc, uint32_t mask) {
  auto &changes = const_cast<Entry &>(entryOf(loc)).ignored_errors;
  // Those of an earlier _Pragma in the same macro can be behind `loc`.
  while (!changes.empty() && changes.back().first >= loc)
    changes.pop_back();
  if (ignoredErrors(loc) == mask)
    return;
  changes.push_back({loc, mask});
  changes_ignored_errors = true;
}

bool SourceManager::isSystem(SourceLoc loc) const {
  const Entry &e = entryOf(loc);
  auto it = std::upper_bound(e.changes.begin(), e.changes.end(), loc,
                             [](SourceLoc l, const LineChange &c) { return l < c.loc; });
  return e.file->is_system || (it != e.changes.begin() && it[-1].is_system);
}

bool SourceManager::hasSystemPart(SourceLoc begin) const {
  const Entry &e = entryOf(begin);
  return e.file->is_system || std::ranges::any_of(e.changes, &LineChange::is_system);
}

std::string_view SourceManager::textFrom(SourceLoc loc) const {
  const Entry &e = entryOf(loc);
  return {e.file->begin + (loc - e.begin), e.file->end};
}

PresumedLoc SourceManager::presumedAsWritten(SourceLoc loc) const {
  if (!loc || entries.empty())
    return {};
  const Entry &e = entryOf(loc);
  uint32_t offset = loc - e.begin, line = lineOf(*e.file, offset);
  PresumedLoc result{e.file->path, line, offset - e.file->lines[line - 1] + 1};
  auto it = std::upper_bound(e.changes.begin(), e.changes.end(), loc,
                             [](SourceLoc l, const LineChange &c) { return l < c.loc; });
  if (it != e.changes.begin()) {
    const LineChange &c = it[-1];
    if (!c.file.empty())
      result.file = c.file;
    result.line = c.line + line - lineOf(*e.file, c.loc - e.begin) - 1;
  }
  return result;
}

bool SourceManager::isEmbed(SourceLoc loc) const {
  loc = shown(loc);
  const Entry &e = entryOf(loc);
  return e.file->begin[loc - e.begin] == '#';
}

std::string_view SourceManager::lineText(SourceLoc loc) const {
  const Entry &e = entryOf(loc);
  const uint32_t line = lineOf(*e.file, loc - e.begin);
  const char *begin = e.file->begin + e.file->lines[line - 1];
  const char *end = static_cast<const char *>(memchr(begin, '\n', e.file->end - begin));
  return {begin, size_t((end ? end : e.file->end) - begin)};
}
