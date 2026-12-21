// SPDX-License-Identifier: GPL-3.0-or-later

// Finds in the text of /proc/self/maps, taken in pieces, the first mapping that ends above an
// address, is not PROT_NONE and meets [guest_lo, guest_hi).
#pragma once
#include <atomic>
#include <cerrno>
#include <cstddef>
#include <cstdint>
#include <cstring>
#include <linux/fs.h>
#include <sys/ioctl.h>
#include <sys/mman.h>
#include <unistd.h>

#ifndef PROCMAP_QUERY
#define PROCFS_IOCTL_MAGIC 'f'
#define PROCMAP_QUERY _IOWR(PROCFS_IOCTL_MAGIC, 17, struct procmap_query)
enum procmap_query_flags {
  PROCMAP_QUERY_VMA_READABLE = 0x01,
  PROCMAP_QUERY_VMA_WRITABLE = 0x02,
  PROCMAP_QUERY_VMA_EXECUTABLE = 0x04,
  PROCMAP_QUERY_VMA_SHARED = 0x08,
  PROCMAP_QUERY_COVERING_OR_NEXT_VMA = 0x10,
  PROCMAP_QUERY_FILE_BACKED_VMA = 0x20,
};
struct procmap_query {
  uint64_t size;
  uint64_t query_flags;
  uint64_t query_addr;
  uint64_t vma_start;
  uint64_t vma_end;
  uint64_t vma_flags;
  uint64_t vma_page_size;
  uint64_t vma_offset;
  uint64_t inode;
  uint32_t dev_major;
  uint32_t dev_minor;
  uint32_t vma_name_size;
  uint32_t build_id_size;
  uint64_t vma_name_addr;
  uint64_t build_id_addr;
};
#endif

namespace idroid::memobj {

inline std::atomic<bool>& procmap_query_enabled() {
  static std::atomic<bool> enabled{true};
  return enabled;
}

class MapsReader {
 public:
  MapsReader(uint64_t at, uint64_t guest_lo, uint64_t guest_hi) : at_(at), glo_(guest_lo), ghi_(guest_hi) {}

  // The next `n` bytes of the text; true once the mapping is found (the fields below).
  bool take(const char* text, size_t n) {
    const char* end = text + n;
    // The line the last piece ended in.
    if (kept_) {
      const char* nl = static_cast<const char*>(memchr(text, '\n', n));
      const size_t more = nl ? static_cast<size_t>(nl - text) : n;
      keep(text, more);
      if (!nl) return false;
      const size_t len = kept_;
      kept_ = 0;
      if (line(line_, line_ + len)) return true;
      text = nl + 1;
    }
    while (text < end) {
      const char* nl = static_cast<const char*>(memchr(text, '\n', static_cast<size_t>(end - text)));
      if (!nl) {
        keep(text, static_cast<size_t>(end - text));
        return false;
      }
      if (line(text, nl)) return true;
      text = nl + 1;
    }
    return false;
  }

  // Streams every non-PROT_NONE mapping in [guest_lo, guest_hi) ending above `at` to `fn()`,
  // returning true once a line at or past `guest_hi` is reached so reading can stop early.
  template <typename Fn>
  bool take_all(const char* text, size_t n, Fn&& fn) {
    const char* end = text + n;
    if (kept_) {
      const char* nl = static_cast<const char*>(memchr(text, '\n', n));
      const size_t more = nl ? static_cast<size_t>(nl - text) : n;
      keep(text, more);
      if (!nl) return false;
      const size_t len = kept_;
      kept_ = 0;
      if (past_hi(line_, line_ + len)) return true;
      if (line(line_, line_ + len)) fn(lo, hi, offset, prot, shared);
      text = nl + 1;
    }
    while (text < end) {
      const char* nl = static_cast<const char*>(memchr(text, '\n', static_cast<size_t>(end - text)));
      if (!nl) {
        keep(text, static_cast<size_t>(end - text));
        return false;
      }
      if (past_hi(text, nl)) return true;
      if (line(text, nl)) fn(lo, hi, offset, prot, shared);
      text = nl + 1;
    }
    return false;
  }

  uint64_t lo = 0, hi = 0, offset = 0;
  int prot = 0;  // as PROT_READ 1, PROT_WRITE 2, PROT_EXEC 4
  bool shared = false;

 private:
  void keep(const char* p, size_t n) {
    const size_t room = sizeof line_ - kept_;
    if (n > room) n = room;  // (a long path's end, which nothing here reads)
    memcpy(line_ + kept_, p, n);
    kept_ += n;
  }
  static uint64_t hex(const char*& p, const char* e) {
    uint64_t v = 0;
    for (; p < e; ++p) {
      if (*p >= '0' && *p <= '9') v = v << 4 | static_cast<uint64_t>(*p - '0');
      else if (*p >= 'a' && *p <= 'f') v = v << 4 | static_cast<uint64_t>(*p - 'a' + 10);
      else break;
    }
    return v;
  }
  bool past_hi(const char* p, const char* e) const {
    const uint64_t a = hex(p, e);
    return p < e && *p == '-' && a >= ghi_;
  }
  // "LO-HI PERM OFFSET ..."
  bool line(const char* p, const char* e) {
    const uint64_t a = hex(p, e);
    if (p == e || *p++ != '-') return false;
    const uint64_t b = hex(p, e);
    if (b <= at_ || b <= glo_ || a >= ghi_) return false;
    if (e - p < 7 || *p++ != ' ') return false;
    const char* perm = p;
    if (perm[0] == '-' && perm[1] == '-' && perm[2] == '-') return false;
    p += 5;
    lo = a < glo_ ? glo_ : a;
    hi = b;
    prot = (perm[0] == 'r' ? 1 : 0) | (perm[1] == 'w' ? 2 : 0) | (perm[2] == 'x' ? 4 : 0);
    shared = perm[3] == 's';
    offset = hex(p, e);
    return true;
  }

  const uint64_t at_, glo_, ghi_;
  char line_[256];
  size_t kept_ = 0;
};

}  // namespace idroid::memobj
