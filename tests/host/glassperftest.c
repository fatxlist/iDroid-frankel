// SPDX-License-Identifier: GPL-3.0-or-later
#include <assert.h>
#include <math.h>
#include <stddef.h>

#include "../../guest/panel/GlassPerfConfig.h"

static void checkDisabled(const char *spec) {
  struct GlassPerfConfig cfg;
  assert(!glassPerfParse(spec, &cfg));
  assert(cfg.maxBackdropScale == 0.0);
  assert(cfg.maxBlurRadius < 0.0);
  assert(!cfg.lightGlass);
  assert(!cfg.freezeClock);
}

int main(void) {
  struct GlassPerfConfig cfg;

  checkDisabled(NULL);
  checkDisabled("");
  checkDisabled("off");
  checkDisabled("0");
  checkDisabled("none");
  checkDisabled("scale=0.25,off");
  checkDisabled("scale=0.01");
  checkDisabled("scale=1.0");
  checkDisabled("scale=2.0");
  checkDisabled("scale=nan");
  checkDisabled("scale=0.25abc");
  checkDisabled("blur=-5");
  checkDisabled("blur=150");
  checkDisabled("unknown=1");

  assert(glassPerfParse("1", &cfg));
  assert(fabs(cfg.maxBackdropScale - 0.25) < 1e-9);
  assert(fabs(cfg.maxBlurRadius - 12.0) < 1e-9);
  assert(cfg.lightGlass && cfg.freezeClock);

  assert(glassPerfParse("all", &cfg));
  assert(fabs(cfg.maxBackdropScale - 0.25) < 1e-9);
  assert(fabs(cfg.maxBlurRadius - 12.0) < 1e-9);
  assert(cfg.lightGlass && cfg.freezeClock);

  assert(glassPerfParse("balanced", &cfg));
  assert(fabs(cfg.maxBackdropScale - 0.25) < 1e-9);
  assert(fabs(cfg.maxBlurRadius - 12.0) < 1e-9);
  assert(cfg.lightGlass && cfg.freezeClock);

  assert(glassPerfParse("scale=0.25", &cfg));
  assert(fabs(cfg.maxBackdropScale - 0.25) < 1e-9);
  assert(cfg.maxBlurRadius < 0.0 && !cfg.lightGlass && !cfg.freezeClock);

  assert(glassPerfParse("scale=0.33", &cfg));
  assert(fabs(cfg.maxBackdropScale - 0.33) < 1e-9);

  assert(glassPerfParse("blur=10", &cfg));
  assert(cfg.maxBackdropScale == 0.0);
  assert(fabs(cfg.maxBlurRadius - 10.0) < 1e-9);
  assert(!cfg.lightGlass && !cfg.freezeClock);

  assert(glassPerfParse("blur=0", &cfg));
  assert(fabs(cfg.maxBlurRadius - 0.0) < 1e-9);

  assert(glassPerfParse("glass=light", &cfg));
  assert(cfg.lightGlass && !cfg.freezeClock && cfg.maxBackdropScale == 0.0 && cfg.maxBlurRadius < 0.0);

  assert(glassPerfParse("clock=freeze", &cfg));
  assert(cfg.freezeClock && !cfg.lightGlass && cfg.maxBackdropScale == 0.0 && cfg.maxBlurRadius < 0.0);

  assert(glassPerfParse(" balanced , clock=off , scale=0.3 ", &cfg));
  assert(fabs(cfg.maxBackdropScale - 0.3) < 1e-9);
  assert(fabs(cfg.maxBlurRadius - 12.0) < 1e-9);
  assert(cfg.lightGlass && !cfg.freezeClock);

  return 0;
}
