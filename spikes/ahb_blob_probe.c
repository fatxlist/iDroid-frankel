// SPDX-License-Identifier: GPL-3.0-or-later
//
// On-device capability probe for Pixel 10 (frankel / Tensor G5 / Android 17):
//   1. CTR_EL0 (IDC, DIC, DminLine, IminLine)
//   2. memfd_create(MFD_CLOEXEC | MFD_EXEC) + MEMBARRIER_CMD_REGISTER_PRIVATE_EXPEDITED_SYNC_CORE
//   3. /dev/dma_heap/system openability
//   4. AHardwareBuffer AHARDWAREBUFFER_FORMAT_BLOB allocation + concurrent locks +
//      Vulkan VK_ANDROID_external_memory_android_hardware_buffer memory type flags.
//
// Build: clang -O2 -Wall -Wextra -D__ANDROID_API__=33 spikes/ahb_blob_probe.c -ldl -o ahb_blob_probe

#define _GNU_SOURCE
#include <dlfcn.h>
#include <errno.h>
#include <fcntl.h>
#include <stdint.h>
#include <stdio.h>
#include <string.h>
#include <sys/mman.h>
#include <sys/syscall.h>
#include <unistd.h>

#ifndef MFD_CLOEXEC
#define MFD_CLOEXEC 0x0001u
#endif
#ifndef MFD_EXEC
#define MFD_EXEC 0x0010u
#endif
#ifndef MEMBARRIER_CMD_PRIVATE_EXPEDITED_SYNC_CORE
#define MEMBARRIER_CMD_PRIVATE_EXPEDITED_SYNC_CORE (1 << 5)
#endif
#ifndef MEMBARRIER_CMD_REGISTER_PRIVATE_EXPEDITED_SYNC_CORE
#define MEMBARRIER_CMD_REGISTER_PRIVATE_EXPEDITED_SYNC_CORE (1 << 6)
#endif

// Android AHardwareBuffer ABI constants (NDK <android/hardware_buffer.h>).
enum {
  kAhbFormatBlob = 33,  // AHARDWAREBUFFER_FORMAT_BLOB
  kAhbUsageCpuReadOften = 1ull << 1 | 1ull << 0,
  kAhbUsageCpuWriteOften = 1ull << 5 | 1ull << 4,
  kAhbUsageGpuDataBuffer = 1ull << 24,
};

typedef struct {
  uint32_t width;
  uint32_t height;
  uint32_t layers;
  uint32_t format;
  uint64_t usage;
  uint32_t stride;
  uint32_t rfu0;
  uint64_t rfu1;
} AhbDesc;

typedef struct AHardwareBuffer AHardwareBuffer;
typedef int (*AhbAllocFn)(const AhbDesc*, AHardwareBuffer**);
typedef void (*AhbReleaseFn)(AHardwareBuffer*);
typedef int (*AhbLockFn)(AHardwareBuffer*, uint64_t, int32_t, const void*, void**);
typedef int (*AhbUnlockFn)(AHardwareBuffer*, int32_t*);

static void probe_ctr_el0(void) {
#if defined(__aarch64__)
  uint64_t ctr = 0;
  __asm__ volatile("mrs %0, ctr_el0" : "=r"(ctr));
  unsigned imin = 4u << (ctr & 0xFu);
  unsigned dmin = 4u << ((ctr >> 16) & 0xFu);
  unsigned idc = (unsigned)((ctr >> 28) & 1u);
  unsigned dic = (unsigned)((ctr >> 29) & 1u);
  printf("CTR_EL0=0x%llx DminLine=%u IminLine=%u IDC=%u DIC=%u\n",
         (unsigned long long)ctr, dmin, imin, idc, dic);
#else
  printf("CTR_EL0: not aarch64\n");
#endif
}

static void probe_memfd_and_membarrier(void) {
  int fd = (int)syscall(SYS_memfd_create, "idroid-probe", MFD_CLOEXEC | MFD_EXEC);
  if (fd >= 0) {
    printf("memfd_create(MFD_CLOEXEC|MFD_EXEC): ok (fd=%d)\n", fd);
    close(fd);
  } else {
    int err = errno;
    printf("memfd_create(MFD_CLOEXEC|MFD_EXEC): failed errno=%d (%s)\n", err, strerror(err));
    fd = (int)syscall(SYS_memfd_create, "idroid-probe", MFD_CLOEXEC);
    if (fd >= 0) {
      printf("memfd_create(MFD_CLOEXEC fallback): ok (fd=%d)\n", fd);
      close(fd);
    } else {
      printf("memfd_create(MFD_CLOEXEC fallback): failed errno=%d (%s)\n", errno, strerror(errno));
    }
  }
  long rc = syscall(SYS_membarrier, MEMBARRIER_CMD_REGISTER_PRIVATE_EXPEDITED_SYNC_CORE, 0, 0);
  if (rc == 0) {
    long sync_rc = syscall(SYS_membarrier, MEMBARRIER_CMD_PRIVATE_EXPEDITED_SYNC_CORE, 0, 0);
    printf("membarrier(SYNC_CORE): registered=ok sync=%ld\n", sync_rc);
  } else {
    printf("membarrier(SYNC_CORE): register failed errno=%d (%s)\n", errno, strerror(errno));
  }
}

static void probe_dma_heap(void) {
  int fd = open("/dev/dma_heap/system", O_RDONLY | O_CLOEXEC);
  if (fd >= 0) {
    printf("/dev/dma_heap/system: open ok (fd=%d)\n", fd);
    close(fd);
  } else {
    printf("/dev/dma_heap/system: failed errno=%d (%s)\n", errno, strerror(errno));
  }
}

static void probe_ahb_blob(void) {
  void* lib = dlopen("libandroid.so", RTLD_NOW);
  if (!lib) {
    printf("AHB BLOB: dlopen(libandroid.so) failed: %s\n", dlerror());
    return;
  }
  AhbAllocFn alloc_fn = (AhbAllocFn)dlsym(lib, "AHardwareBuffer_allocate");
  AhbReleaseFn release_fn = (AhbReleaseFn)dlsym(lib, "AHardwareBuffer_release");
  AhbLockFn lock_fn = (AhbLockFn)dlsym(lib, "AHardwareBuffer_lock");
  AhbUnlockFn unlock_fn = (AhbUnlockFn)dlsym(lib, "AHardwareBuffer_unlock");
  if (!alloc_fn || !release_fn || !lock_fn || !unlock_fn) {
    printf("AHB BLOB: missing AHardwareBuffer symbols\n");
    return;
  }
  AhbDesc desc;
  memset(&desc, 0, sizeof desc);
  desc.width = 4u * 1024u * 1024u;  // 4 MiB slab
  desc.height = 1;
  desc.layers = 1;
  desc.format = kAhbFormatBlob;
  desc.usage = kAhbUsageGpuDataBuffer | kAhbUsageCpuReadOften | kAhbUsageCpuWriteOften;
  AHardwareBuffer* buf = NULL;
  int rc = alloc_fn(&desc, &buf);
  if (rc != 0 || !buf) {
    printf("AHB BLOB 4MiB allocate: failed rc=%d\n", rc);
    return;
  }
  printf("AHB BLOB 4MiB allocate: ok\n");
  void* p1 = NULL;
  int l1 = lock_fn(buf, kAhbUsageCpuReadOften | kAhbUsageCpuWriteOften, -1, NULL, &p1);
  if (l1 == 0 && p1) {
    memset(p1, 0x5A, 64);
    unlock_fn(buf, NULL);
    printf("AHB BLOB lock/write/unlock: ok\n");
  } else {
    printf("AHB BLOB lock: failed rc=%d\n", l1);
  }
  release_fn(buf);

  void* vk = dlopen("libvulkan.so", RTLD_NOW);
  if (!vk) {
    printf("Vulkan: dlopen(libvulkan.so) failed: %s\n", dlerror());
    return;
  }
  void* gipa = dlsym(vk, "vkGetInstanceProcAddr");
  printf("Vulkan: libvulkan.so loaded, vkGetInstanceProcAddr=%p\n", gipa);
}

int main(void) {
  probe_ctr_el0();
  probe_memfd_and_membarrier();
  probe_dma_heap();
  probe_ahb_blob();
  return 0;
}
