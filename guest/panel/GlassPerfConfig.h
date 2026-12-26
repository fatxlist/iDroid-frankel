// SPDX-License-Identifier: GPL-3.0-or-later
#ifndef IDROID_GLASS_PERF_CONFIG_H
#define IDROID_GLASS_PERF_CONFIG_H

#include <math.h>
#include <stdbool.h>
#include <stdlib.h>
#include <string.h>

struct GlassPerfConfig {
  double maxBackdropScale;  // <= 0: disabled; valid range [0.05, 1.0)
  double maxBlurRadius;     // < 0: disabled; valid range [0.0, 100.0]
  bool lightGlass;          // disable secondary Liquid Glass lens refraction / highlight passes
  bool freezeClock;         // freeze Home Screen Clock icon second hand in idle
};

static inline bool glassPerfTokenEquals(const char *s, size_t len, const char *lit) {
  return strlen(lit) == len && memcmp(s, lit, len) == 0;
}

static inline bool glassPerfParseDouble(const char *s, size_t len, double *out) {
  if (!len || len >= 64) return false;
  char buf[64];
  memcpy(buf, s, len);
  buf[len] = '\0';
  char *end = NULL;
  double v = strtod(buf, &end);
  if (end != buf + len || !isfinite(v)) return false;
  *out = v;
  return true;
}

static inline bool glassPerfParse(const char *spec, struct GlassPerfConfig *out) {
  out->maxBackdropScale = 0.0;
  out->maxBlurRadius = -1.0;
  out->lightGlass = false;
  out->freezeClock = false;
  if (!spec || !*spec) return false;

  const char *p = spec;
  while (*p) {
    const char *comma = strchr(p, ',');
    const char *end = comma ? comma : p + strlen(p);
    const char *s = p;
    while (s < end && (*s == ' ' || *s == '\t')) ++s;
    const char *e = end;
    while (e > s && (e[-1] == ' ' || e[-1] == '\t')) --e;
    size_t len = (size_t)(e - s);

    if (len > 0) {
      if (glassPerfTokenEquals(s, len, "0") ||
          glassPerfTokenEquals(s, len, "off") ||
          glassPerfTokenEquals(s, len, "none")) {
        out->maxBackdropScale = 0.0;
        out->maxBlurRadius = -1.0;
        out->lightGlass = false;
        out->freezeClock = false;
      } else if (glassPerfTokenEquals(s, len, "1") ||
                 glassPerfTokenEquals(s, len, "all") ||
                 glassPerfTokenEquals(s, len, "balanced")) {
        out->maxBackdropScale = 0.25;
        out->maxBlurRadius = 12.0;
        out->lightGlass = true;
        out->freezeClock = true;
      } else if (len > 6 && memcmp(s, "scale=", 6) == 0) {
        const char *val = s + 6;
        size_t vlen = len - 6;
        double v = 0.0;
        if (glassPerfTokenEquals(val, vlen, "0") ||
            glassPerfTokenEquals(val, vlen, "off")) {
          out->maxBackdropScale = 0.0;
        } else if (glassPerfParseDouble(val, vlen, &v) && v >= 0.05 && v < 1.0) {
          out->maxBackdropScale = v;
        }
      } else if (len > 5 && memcmp(s, "blur=", 5) == 0) {
        const char *val = s + 5;
        size_t vlen = len - 5;
        double v = 0.0;
        if (glassPerfTokenEquals(val, vlen, "off")) {
          out->maxBlurRadius = -1.0;
        } else if (glassPerfParseDouble(val, vlen, &v) && v >= 0.0 && v <= 100.0) {
          out->maxBlurRadius = v;
        }
      } else if (len > 6 && memcmp(s, "glass=", 6) == 0) {
        const char *val = s + 6;
        size_t vlen = len - 6;
        if (glassPerfTokenEquals(val, vlen, "light") ||
            glassPerfTokenEquals(val, vlen, "1")) {
          out->lightGlass = true;
        } else if (glassPerfTokenEquals(val, vlen, "off") ||
                   glassPerfTokenEquals(val, vlen, "0")) {
          out->lightGlass = false;
        }
      } else if (len > 6 && memcmp(s, "clock=", 6) == 0) {
        const char *val = s + 6;
        size_t vlen = len - 6;
        if (glassPerfTokenEquals(val, vlen, "freeze") ||
            glassPerfTokenEquals(val, vlen, "1")) {
          out->freezeClock = true;
        } else if (glassPerfTokenEquals(val, vlen, "off") ||
                   glassPerfTokenEquals(val, vlen, "0")) {
          out->freezeClock = false;
        }
      }
    }

    p = comma ? comma + 1 : end;
  }

  return out->maxBackdropScale > 0.0 || out->maxBlurRadius >= 0.0 ||
         out->lightGlass || out->freezeClock;
}

#endif
