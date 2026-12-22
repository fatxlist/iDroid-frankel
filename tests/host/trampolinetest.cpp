// SPDX-License-Identifier: GPL-3.0-or-later
//
// Host test for dual-mapped memfd_create(MFD_CLOEXEC | MFD_EXEC) trampolines
// and MEMBARRIER_CMD_PRIVATE_EXPEDITED_SYNC_CORE.

#ifndef _GNU_SOURCE
#define _GNU_SOURCE
#endif
#include <cerrno>
#include <cstdint>
#include <cstdio>
#include <cstring>
#include <sys/mman.h>
#include <sys/syscall.h>
#include <unistd.h>

static int failures = 0;

static void check(bool ok, const char* what) {
  printf("%s %s\n", ok ? "ok" : "FAIL", what);
  if (!ok) ++failures;
}

int main() {
  constexpr unsigned kMfdCloexec = 0x0001u;
  constexpr unsigned kMfdExec = 0x0010u;
  constexpr int kSyncCore = (1 << 5);
  constexpr int kRegisterSyncCore = (1 << 6);

  int fd = static_cast<int>(syscall(SYS_memfd_create, "idroid-tramp-test", kMfdCloexec | kMfdExec));
  if (fd < 0 && errno == EINVAL)
    fd = static_cast<int>(syscall(SYS_memfd_create, "idroid-tramp-test", kMfdCloexec));
  check(fd >= 0, "memfd_create succeeds");
  if (fd >= 0) {
    const size_t len = static_cast<size_t>(sysconf(_SC_PAGESIZE));
    check(ftruncate(fd, static_cast<off_t>(len)) == 0, "ftruncate succeeds");
    void* rw = mmap(nullptr, len, PROT_READ | PROT_WRITE, MAP_SHARED, fd, 0);
    check(rw != MAP_FAILED, "RW MAP_SHARED succeeds");
    if (rw != MAP_FAILED) {
      // mov w0, #42; ret
      const uint32_t code[2] = {0x52800540u, 0xD65F03C0u};
      memcpy(rw, code, sizeof code);
      void* rx = mmap(nullptr, len, PROT_READ | PROT_EXEC, MAP_SHARED, fd, 0);
      if (rx != MAP_FAILED) {
        __builtin___clear_cache(static_cast<char*>(rx), static_cast<char*>(rx) + len);
        bool reg = syscall(SYS_membarrier, kRegisterSyncCore, 0, 0) == 0;
        if (reg) {
          check(syscall(SYS_membarrier, kSyncCore, 0, 0) == 0, "membarrier SYNC_CORE succeeds");
        } else {
          printf("skip membarrier SYNC_CORE unavailable (errno=%d)\n", errno);
        }
        using Fn = int (*)();
        int val = reinterpret_cast<Fn>(rx)();
        check(val == 42, "dual-mapped RX code returns 42");
        munmap(rx, len);
      } else {
        printf("skip RX MAP_SHARED blocked on this host (errno=%d)\n", errno);
      }
      munmap(rw, len);
    }
    close(fd);
  }
  return failures ? 1 : 0;
}
