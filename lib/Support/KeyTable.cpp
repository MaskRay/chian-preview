//===- KeyTable.cpp - A set of keys that processes share ------------------===//
#include "Support/KeyTable.h"
#include <atomic>
#include <cstdlib>
#include <fcntl.h>
#include <sys/mman.h>
#include <sys/stat.h>
#include <unistd.h>

namespace lamvil {
constexpr size_t num_slots = 1 << 18, num_probes = 8, table_size = num_slots * sizeof(uint64_t);

KeyTable::KeyTable(const std::string &path) {
  int fd = ::open(path.c_str(), O_RDWR | O_CLOEXEC);
  if (fd < 0) {
    // Another process must not see a file that does not have its size yet.
    std::string temporary = path + ".XXXXXX";
    const int made = mkstemp(temporary.data());
    if (made < 0)
      return;
    const bool is_made = !ftruncate(made, table_size) && !rename(temporary.c_str(), path.c_str());
    close(made);
    if (!is_made)
      unlink(temporary.c_str());
    fd = ::open(path.c_str(), O_RDWR | O_CLOEXEC);
    if (fd < 0)
      return;
  }
  struct stat st;
  if (!fstat(fd, &st) && st.st_size == off_t(table_size))
    if (void *p = mmap(nullptr, table_size, PROT_READ | PROT_WRITE, MAP_SHARED, fd, 0); p != MAP_FAILED)
      slots = static_cast<uint64_t *>(p);
  close(fd);
}

KeyTable::~KeyTable() {
  if (slots)
    munmap(slots, table_size);
}

static uint64_t load(uint64_t &slot) { return std::atomic_ref(slot).load(std::memory_order_relaxed); }

// 0 is in a free slot.
static uint64_t stored(uint64_t key) { return key ? key : 1; }

bool KeyTable::contains(uint64_t key) const {
  key = stored(key);
  for (size_t i = 0; slots && i != num_probes; ++i)
    if (const uint64_t found = load(slots[(key + i) % num_slots]); found == key || !found)
      return found;
  return false;
}

void KeyTable::add(uint64_t key) {
  if (!slots)
    return;
  key = stored(key);
  // If all are taken, one of them loses its key.
  uint64_t *slot = &slots[(key + (key >> 32) % num_probes) % num_slots];
  for (size_t i = 0; i != num_probes; ++i)
    if (uint64_t &s = slots[(key + i) % num_slots]; load(s) == key || !load(s)) {
      slot = &s;
      break;
    }
  std::atomic_ref(*slot).store(key, std::memory_order_relaxed);
}
} // namespace lamvil
