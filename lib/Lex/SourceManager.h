//===- SourceManager.h - The files of a translation unit --------*- C++ -*-===//
#pragma once

#include "Lex/Token.h"
#include "Support/DenseMap.h"
#include <deque>
#include <string>
#include <unordered_map>
#include <vector>

namespace lamvil {
// A file, or definitions of the command line.
struct SourceText {
  // As it is written in diagnostics and __FILE__.
  std::string path;
  // The bytes from end on are 0.
  const char *begin = nullptr, *end = nullptr;
  // If this is a macro, nothing in the file is used.
  Identifier *guard = nullptr;
  bool is_once = false, was_included = false;
  // The place in the list of directories, for #include_next.
  uint32_t directory = ~0u;
  bool is_system = false;
  // The offsets of the lines; empty until they are needed.
  std::vector<uint32_t> lines;
  // The result of the last lineOf().
  uint32_t last_line = 1;
};

// Errors that belong to a warning: -Wno-NAME, -Wno-error=NAME and #pragma GCC diagnostic turn them off.
enum IgnorableErrors : uint32_t {
  // a < b < c
  ChainedComparisons = 1,
  // C++17: register int i;
  RegisterVariables = 2,
  // Narrowing stays an error in templates, where it decides what fits.
  NarrowingConversions = 4,
  // C: a call without a declaration, a return statement without a value, and a declaration without a type.
  ImplicitFunctions = 8,
  ImplicitInts = 16,
  // C: pointers convert to those of other types, or only those to functions, and to integers and back.
  IncompatiblePointers = 32,
  IncompatibleFunctions = 64,
  IntConversions = 128,
};
// The bits of a warning or a group of warnings.
uint32_t ignorableErrors(std::string_view name, const LangOptions &lang);

struct IncludeDirectory {
  std::string path;
  bool is_system;
  bool is_framework = false;
};

struct PresumedLoc {
  std::string_view file;
  uint32_t line = 0, column = 0;
};

// From -ffile-prefix-map= and the like: pairs of a prefix and what replaces it. The first that matches is used.
using PrefixMap = std::vector<std::pair<std::string, std::string>>;
std::string remapPath(const PrefixMap &map, std::string_view path);

// Owns the texts of files. Each time that one is entered it gets a range of
// locations of its own.
class SourceManager {
  // #line or a line marker: the line after `loc` is `line` of `file`, which may be one of the system.
  struct LineChange {
    SourceLoc loc;
    uint32_t line;
    bool is_system;
    std::string_view file;
  };
  struct Entry {
    SourceLoc begin;
    SourceText *file;
    SourceLoc included_at;
    std::vector<LineChange> changes;
    // The errors that are ignored from a place on, sorted by it.
    std::vector<std::pair<SourceLoc, uint32_t>> ignored_errors;
    // A header that an earlier compilation has checked, by the table of known headers.
    bool is_known = false;
  };
  std::vector<Entry> entries;
  std::deque<SourceText> files;
  std::vector<std::unique_ptr<char[]>> texts;
  std::unordered_map<std::string, SourceText *> files_by_path;
  // Whether they exist, of those in which a file was not found.
  std::unordered_map<std::string, bool> directories;
  // By device and number.
  DenseMap<std::pair<uint64_t, uint64_t>, SourceText *> files_by_inode;
  SourceLoc next = 1;
  const DenseMap<SourceLoc, SourceLoc> *arguments = nullptr;
  bool changes_ignored_errors = false;

  static uint32_t lineOf(SourceText &file, uint32_t offset);
  const Entry &entryOf(SourceLoc loc) const;

public:
  // Whether the source is the output of a preprocessor, and the file in the line marker that it starts with.
  bool is_preprocessed = false;
  std::string_view original_name;
  // By options.
  uint32_t ignored_errors = 0;
  // Of __FILE__ and what else becomes a string of the program.
  PrefixMap macro_prefixes;

  // Null if there is no such file.
  SourceText *open(const std::string &path);
  // open() for a directory in which many names are looked up.
  SourceText *addText(std::string name, std::string_view text);
  // open() returns `text` for `path`, which need not exist, and for other paths of the same file.
  void remap(const std::string &path, std::string_view text);
  // Returns the location of its first character.
  SourceLoc enter(SourceText *file, SourceLoc included_at);
  // `file` stays as it is if that is empty.
  void changeLine(SourceLoc loc, uint32_t line, std::string_view file, bool is_system);

  // The errors that are ignored at `loc`.
  uint32_t ignoredErrors(SourceLoc loc) const;
  bool ignores(IgnorableErrors error, SourceLoc loc) const {
    return (changes_ignored_errors ? ignoredErrors(loc) : ignored_errors) & error;
  }
  // From `loc` on to the next change or the end of its file.
  void setIgnoredErrors(SourceLoc loc, uint32_t mask);

  SourceText &fileOf(SourceLoc loc) const { return *entryOf(loc).file; }
  bool isSystem(SourceLoc loc) const;
  // Whether some of what was entered at `begin` is of the system.
  bool hasSystemPart(SourceLoc begin) const;
  // Whether errors in what is not used at `loc` need not be looked for: the system or a known header has it.
  bool isChecked(SourceLoc loc) const { return loc && (entryOf(loc).is_known || isSystem(loc)); }
  // `begin`: that of an inclusion.
  void setKnown(SourceLoc begin) { const_cast<Entry &>(entryOf(begin)).is_known = true; }
  SourceLoc includedAt(SourceLoc loc) const { return entryOf(loc).included_at; }
  // In a preprocessed source, line markers tell. Without them everything can be that of a header.
  bool isInHeader(SourceLoc loc) const {
    return includedAt(loc) || (is_preprocessed && (original_name.empty() || presumed(loc).file != original_name));
  }
  // PreprocessingRecord::arguments, once the preprocessor is through: its own messages are where the tokens are.
  void setArguments(const DenseMap<SourceLoc, SourceLoc> &map) { arguments = &map; }
  // The place that messages have for `loc`: for a token in a macro argument, that of the macro's name.
  SourceLoc shown(SourceLoc loc) const {
    if (!arguments)
      return loc;
    const auto it = arguments->find(loc);
    return it == arguments->end() ? loc : it->second;
  }
  // As #line says: of shown(loc), or of `loc` itself.
  PresumedLoc presumed(SourceLoc loc) const { return presumedAsWritten(shown(loc)); }
  PresumedLoc presumedAsWritten(SourceLoc loc) const;
  // The text from `loc` to the end of its file.
  std::string_view textFrom(SourceLoc loc) const;
  // The line without its end.
  std::string_view lineText(SourceLoc loc) const;
  // Whether #embed is there: the location of the numbers that it stands for.
  bool isEmbed(SourceLoc loc) const;
  // The files that were read, in the order of their beginnings, without texts that are no files.
  std::vector<const SourceText *> entered() const;
};
} // namespace lamvil
