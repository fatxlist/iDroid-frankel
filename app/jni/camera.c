// SPDX-License-Identifier: GPL-3.0-or-later
#include <jni.h>
#include <stdint.h>
#include <string.h>

typedef uint8_t Bytes16 __attribute__((vector_size(16)));

// The two Camera2 views can share an interleaved plane in either order.
// Read each row once. Neither view alone promises the final padding byte.
JNIEXPORT jboolean JNICALL Java_dev_idroid_panel_CameraYuv_packChroma(
    JNIEnv* env, jclass type, jbyteArray output, jint offset, jobject u, jint up,
    jobject v, jint vp, jint stride, jint width, jint rows, jboolean rotate) {
  (void)type;
  if (width < 2 || (width & 1) || rows < 1 || stride < width || up < 0 || vp < 0 || offset < 0 ||
      (int64_t)width * rows + offset > (*env)->GetArrayLength(env, output)) return JNI_FALSE;
  const int64_t span = (int64_t)stride * (rows - 1) + width - 1;
  if ((*env)->GetDirectBufferCapacity(env, u) < up + span ||
      (*env)->GetDirectBufferCapacity(env, v) < vp + span) return JNI_FALSE;
  const uint8_t* cb = (*env)->GetDirectBufferAddress(env, u);
  const uint8_t* cr = (*env)->GetDirectBufferAddress(env, v);
  if (!cb || !cr) return JNI_FALSE;
  cb += up;
  cr += vp;
  if (cb + 1 != cr && cr + 1 != cb) return JNI_FALSE;
  const int vu = cr + 1 == cb;
  // No JNI calls or blocking work while the destination is pinned.
  uint8_t* dst = (*env)->GetPrimitiveArrayCritical(env, output, NULL);
  if (!dst) return JNI_FALSE;
  for (int row = 0; row < rows; ++row) {
    const size_t base = (size_t)row * stride;
    const uint8_t* src = (vu ? cr : cb) + base;
    uint8_t* out = dst + offset + (rotate ? rows - 1 - row : row) * width;
    if (!rotate && !vu) {
      memcpy(out, src, width - 1);
      out[width - 1] = cr[base + width - 2];
    } else {
      // Leave the last pair to the separate views, including on tight rows.
      int x = 0;
      // Use the same shuffles in host tests and on arm64 (NEON rev16/rev64).
      // memcpy permits unaligned rows and the nine-byte guest header.
      for (; x <= width - 18; x += 16) {
        Bytes16 block;
        memcpy(&block, src + x, sizeof block);
        if (!rotate) {
          block = __builtin_shufflevector(block, block, 1,0,3,2,5,4,7,6,9,8,11,10,13,12,15,14);
        } else if (vu) {
          block = __builtin_shufflevector(block, block, 15,14,13,12,11,10,9,8,7,6,5,4,3,2,1,0);
        } else {
          block = __builtin_shufflevector(block, block, 14,15,12,13,10,11,8,9,6,7,4,5,2,3,0,1);
        }
        memcpy(out + (rotate ? width - 16 - x : x), &block, sizeof block);
      }
      for (; x < width - 2; x += 2) {
        const int to = rotate ? width - 2 - x : x;
        out[to] = src[x + vu];
        out[to + 1] = src[x + !vu];
      }
      const int last = rotate ? 0 : width - 2;
      out[last] = cb[base + width - 2];
      out[last + 1] = cr[base + width - 2];
    }
  }
  (*env)->ReleasePrimitiveArrayCritical(env, output, dst, 0);
  return JNI_TRUE;
}

JNIEXPORT jboolean JNICALL Java_dev_idroid_panel_CameraYuv_sameBytes(JNIEnv* env, jclass type,
    jobject a, jint first, jobject b, jint second, jint length) {
  (void)type;
  if (first < 0 || second < 0 || length <= 0 ||
      (*env)->GetDirectBufferCapacity(env, a) < (jlong)first + length ||
      (*env)->GetDirectBufferCapacity(env, b) < (jlong)second + length)
    return JNI_FALSE;
  const uint8_t* u = (*env)->GetDirectBufferAddress(env, a);
  const uint8_t* v = (*env)->GetDirectBufferAddress(env, b);
  if (!u || !v) return JNI_FALSE;
  // Two views of the same decoder memory need no reads at all.
  return u + first == v + second || memcmp(u + first, v + second, (size_t)length) == 0;
}
