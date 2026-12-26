// SPDX-License-Identifier: GPL-3.0-or-later
#import <Foundation/Foundation.h>
#import <objc/message.h>
#import <objc/runtime.h>
#include <dispatch/dispatch.h>
#include <stdbool.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>

#include "GlassPerfConfig.h"

// Opt-in SpringBoard graphics and idle-power tweaks for iOS 27.2.1 (24B156), controlled by
// IDROID_SPRINGBOARD_PERF (e.g. "scale=0.25", "scale=0.25,blur=12,glass=light,clock=freeze").
static struct GlassPerfConfig gConfig;

static bool hasMethod(Class cls, const char *name, const char *type) {
  if (!cls) return false;
  Method m = class_getInstanceMethod(cls, sel_registerName(name));
  return m && !strcmp(method_getTypeEncoding(m), type);
}

static void *replaceMethod(Class cls, const char *name, void *with) {
  return (void *)method_setImplementation(class_getInstanceMethod(cls, sel_registerName(name)), (IMP)with);
}

static id clampNumber(id value, double limit) {
  if (value && [value isKindOfClass:[NSNumber class]] && [value doubleValue] > limit)
    return [NSNumber numberWithDouble:limit];
  return value;
}

// --- CABackdropLayer scale clamping ---
static void (*origSetScale)(id, SEL, double);
static id (*origDefaultValueForKey)(id, SEL, id);
static id (*origBackdropInit)(id, SEL);
static Class gBackdropSuper;
static SEL selSetScale;

static void hookedSetScale(id self, SEL cmd, double scale) {
  if (scale > gConfig.maxBackdropScale) scale = gConfig.maxBackdropScale;
  origSetScale(self, cmd, scale);
}

static id hookedDefaultValueForKey(id self, SEL cmd, id key) {
  if (key && [key isKindOfClass:[NSString class]] && [key isEqualToString:@"scale"])
    return [NSNumber numberWithDouble:gConfig.maxBackdropScale];
  return origDefaultValueForKey(self, cmd, key);
}

static id hookedBackdropInit(id self, SEL cmd) {
  if (origBackdropInit) {
    self = origBackdropInit(self, cmd);
  } else {
    struct objc_super sup = {self, gBackdropSuper};
    self = ((id (*)(struct objc_super *, SEL))objc_msgSendSuper)(&sup, cmd);
  }
  if (self) origSetScale(self, selSetScale, gConfig.maxBackdropScale);
  return self;
}

// --- CAFilter / CoreMaterial / Liquid Glass ---
static void (*origFilterSetValue)(id, SEL, id, id);
static void (*origFilterSetEnabled)(id, SEL, BOOL);
static id (*origFilterWithType)(id, SEL, id);
static void (*origMtSetValue)(id, SEL, id, id, id, id, BOOL);
static void (*origSdfGaussianRadius)(id, SEL, double);
static void (*origGlassDispHeight)(id, SEL, double);
static void (*origGlassDispCurvature)(id, SEL, double);
static void (*origGlassHighlightAmount)(id, SEL, double);
static void (*origKeyFillKeyAmount)(id, SEL, double);
static void (*origKeyFillFillAmount)(id, SEL, double);
static SEL selFilterType;
static SEL selFilterSetEnabled;

static bool isGlassRefractionKey(id key) {
  return [key isEqualToString:@"inputRefractionAmount"] ||
         [key isEqualToString:@"inputRefractionHeight"] ||
         [key isEqualToString:@"inputInnerRefractionAmount"] ||
         [key isEqualToString:@"inputInnerRefractionHeight"] ||
         [key isEqualToString:@"inputOuterRefractionAmount"] ||
         [key isEqualToString:@"inputOuterRefractionHeight"] ||
         [key isEqualToString:@"inputRefractionOpacity"];
}

static void hookedFilterSetValue(id self, SEL cmd, id value, id key) {
  if (key && [key isKindOfClass:[NSString class]]) {
    id type = ((id (*)(id, SEL))objc_msgSend)(self, selFilterType);
    if (type && [type isKindOfClass:[NSString class]]) {
      if (gConfig.maxBlurRadius >= 0.0) {
        if (([type isEqualToString:@"gaussianBlur"] || [type isEqualToString:@"variableBlur"]) &&
            [key isEqualToString:@"inputRadius"]) {
          value = clampNumber(value, gConfig.maxBlurRadius);
        } else if ([type isEqualToString:@"glassBackground"] &&
                   ([key isEqualToString:@"inputBlurRadius"] ||
                    [key isEqualToString:@"inputBleedBlurRadius"] ||
                    [key isEqualToString:@"inputBlurFillBlurRadius"])) {
          value = clampNumber(value, gConfig.maxBlurRadius);
        }
      }
      if (gConfig.lightGlass && [type isEqualToString:@"glassBackground"] && isGlassRefractionKey(key)) {
        value = [NSNumber numberWithDouble:0.0];
      }
    }
  }
  origFilterSetValue(self, cmd, value, key);
}

static void hookedFilterSetEnabled(id self, SEL cmd, BOOL enabled) {
  if (enabled) {
    id type = ((id (*)(id, SEL))objc_msgSend)(self, selFilterType);
    if (type && [type isKindOfClass:[NSString class]] && [type isEqualToString:@"glassForeground"])
      enabled = NO;
  }
  origFilterSetEnabled(self, cmd, enabled);
}

static id hookedFilterWithType(id self, SEL cmd, id type) {
  id filter = origFilterWithType(self, cmd, type);
  if (filter && type && [type isKindOfClass:[NSString class]] && [type isEqualToString:@"glassForeground"])
    origFilterSetEnabled(filter, selFilterSetEnabled, NO);
  return filter;
}

static void hookedMtSetValue(id self, SEL cmd, id value, id filterType, id valueKey, id order, BOOL remove) {
  if (valueKey && filterType &&
      [valueKey isKindOfClass:[NSString class]] && [valueKey isEqualToString:@"inputRadius"] &&
      [filterType isKindOfClass:[NSString class]] &&
      ([filterType isEqualToString:@"gaussianBlur"] || [filterType isEqualToString:@"variableBlur"])) {
    value = clampNumber(value, gConfig.maxBlurRadius);
  }
  origMtSetValue(self, cmd, value, filterType, valueKey, order, remove);
}

static void hookedSdfGaussianRadius(id self, SEL cmd, double radius) {
  if (radius > gConfig.maxBlurRadius) radius = gConfig.maxBlurRadius;
  origSdfGaussianRadius(self, cmd, radius);
}

static void hookedGlassDispHeight(id self, SEL cmd, double height) {
  (void)height;
  origGlassDispHeight(self, cmd, 0.0);
}

static void hookedGlassDispCurvature(id self, SEL cmd, double curvature) {
  (void)curvature;
  origGlassDispCurvature(self, cmd, 0.0);
}

static void hookedGlassHighlightAmount(id self, SEL cmd, double amount) {
  (void)amount;
  origGlassHighlightAmount(self, cmd, 0.0);
}

static void hookedKeyFillKeyAmount(id self, SEL cmd, double amount) {
  (void)amount;
  origKeyFillKeyAmount(self, cmd, 0.0);
}

static void hookedKeyFillFillAmount(id self, SEL cmd, double amount) {
  (void)amount;
  origKeyFillFillAmount(self, cmd, 0.0);
}

// --- Clock icon second-hand freeze ---
static NSHashTable *gClockIcons;
static dispatch_source_t gClockMinuteTimer;
static SEL selDisplayLink;
static SEL selSetDisplayLink;
static SEL selTickTimer;
static SEL selSetTickTimer;
static SEL selInvalidate;
static SEL selUpdateUnanimated;
static SEL selWindow;

static void stopClockTimers(id icon) {
  id link = ((id (*)(id, SEL))objc_msgSend)(icon, selDisplayLink);
  if (link) {
    ((void (*)(id, SEL))objc_msgSend)(link, selInvalidate);
    ((void (*)(id, SEL, id))objc_msgSend)(icon, selSetDisplayLink, nil);
  }
  id timer = ((id (*)(id, SEL))objc_msgSend)(icon, selTickTimer);
  if (timer) {
    ((void (*)(id, SEL))objc_msgSend)(timer, selInvalidate);
    ((void (*)(id, SEL, id))objc_msgSend)(icon, selSetTickTimer, nil);
  }
}

static void refreshClockIconsMinute(void *unused) {
  (void)unused;
  if (!gClockIcons) return;
  @autoreleasepool {
    for (id icon in [gClockIcons allObjects]) {
      if (((id (*)(id, SEL))objc_msgSend)(icon, selWindow))
        ((void (*)(id, SEL))objc_msgSend)(icon, selUpdateUnanimated);
    }
  }
}

static void trackClockIcon(id icon) {
  if (!icon || ![NSThread isMainThread]) return;
  if (!gClockIcons) gClockIcons = [[NSHashTable weakObjectsHashTable] retain];
  [gClockIcons addObject:icon];
  if (!gClockMinuteTimer) {
    gClockMinuteTimer = dispatch_source_create(DISPATCH_SOURCE_TYPE_TIMER, 0, 0, dispatch_get_main_queue());
    if (gClockMinuteTimer) {
      time_t now = time(NULL);
      int64_t delaySec = 60 - (now % 60);
      dispatch_source_set_timer(gClockMinuteTimer,
                                dispatch_walltime(NULL, delaySec * (int64_t)NSEC_PER_SEC),
                                60 * NSEC_PER_SEC,
                                1 * NSEC_PER_SEC);
      dispatch_source_set_event_handler_f(gClockMinuteTimer, refreshClockIconsMinute);
      dispatch_resume(gClockMinuteTimer);
    }
  }
}

static BOOL hookedShouldAnimateClock(id self, SEL cmd) {
  (void)cmd;
  trackClockIcon(self);
  stopClockTimers(self);
  return NO;
}

static void hookedResetDisplayLink(id self, SEL cmd) {
  (void)cmd;
  trackClockIcon(self);
  stopClockTimers(self);
}

static void hookedResetTickTimer(id self, SEL cmd) {
  (void)cmd;
  trackClockIcon(self);
  stopClockTimers(self);
}

__attribute__((constructor)) static void installGlassPerf(void) {
  if (!glassPerfParse(getenv("IDROID_SPRINGBOARD_PERF"), &gConfig)) return;
  @autoreleasepool {
    Class backdrop = objc_lookUpClass("CABackdropLayer");
    if (gConfig.maxBackdropScale > 0.0 && hasMethod(backdrop, "setScale:", "v24@0:8d16")) {
      selSetScale = sel_registerName("setScale:");
      origSetScale = replaceMethod(backdrop, "setScale:", hookedSetScale);
      if (hasMethod(object_getClass(backdrop), "defaultValueForKey:", "@24@0:8@16"))
        origDefaultValueForKey = replaceMethod(object_getClass(backdrop), "defaultValueForKey:", hookedDefaultValueForKey);
      SEL selInit = sel_registerName("init");
      gBackdropSuper = class_getSuperclass(backdrop);
      if (!class_addMethod(backdrop, selInit, (IMP)hookedBackdropInit, "@16@0:8") &&
          hasMethod(backdrop, "init", "@16@0:8")) {
        origBackdropInit = replaceMethod(backdrop, "init", hookedBackdropInit);
      }
    }

    if (gConfig.maxBlurRadius >= 0.0 || gConfig.lightGlass) {
      Class filterCls = objc_lookUpClass("CAFilter");
      if (hasMethod(filterCls, "type", "@16@0:8") &&
          hasMethod(filterCls, "setValue:forKey:", "v32@0:8@16@24")) {
        selFilterType = sel_registerName("type");
        origFilterSetValue = replaceMethod(filterCls, "setValue:forKey:", hookedFilterSetValue);
        if (gConfig.lightGlass &&
            hasMethod(filterCls, "setEnabled:", "v20@0:8B16") &&
            hasMethod(object_getClass(filterCls), "filterWithType:", "@24@0:8@16")) {
          selFilterSetEnabled = sel_registerName("setEnabled:");
          origFilterSetEnabled = replaceMethod(filterCls, "setEnabled:", hookedFilterSetEnabled);
          origFilterWithType = replaceMethod(object_getClass(filterCls), "filterWithType:", hookedFilterWithType);
        }
      }
      if (gConfig.maxBlurRadius >= 0.0) {
        if (hasMethod(backdrop, "_mt_setValue:forFilterOfType:valueKey:filterOrder:removingIfIdentity:", "v52@0:8@16@24@32@40B48"))
          origMtSetValue = replaceMethod(backdrop, "_mt_setValue:forFilterOfType:valueKey:filterOrder:removingIfIdentity:", hookedMtSetValue);
        Class sdfLayer = objc_lookUpClass("CASDFLayer");
        if (hasMethod(sdfLayer, "setGaussianRadius:", "v24@0:8d16"))
          origSdfGaussianRadius = replaceMethod(sdfLayer, "setGaussianRadius:", hookedSdfGaussianRadius);
      }
      if (gConfig.lightGlass) {
        Class disp = objc_lookUpClass("CASDFGlassDisplacementEffect");
        if (hasMethod(disp, "setHeight:", "v24@0:8d16"))
          origGlassDispHeight = replaceMethod(disp, "setHeight:", hookedGlassDispHeight);
        if (hasMethod(disp, "setCurvature:", "v24@0:8d16"))
          origGlassDispCurvature = replaceMethod(disp, "setCurvature:", hookedGlassDispCurvature);
        Class highlight = objc_lookUpClass("CASDFGlassHighlightEffect");
        if (hasMethod(highlight, "setAmount:", "v24@0:8d16"))
          origGlassHighlightAmount = replaceMethod(highlight, "setAmount:", hookedGlassHighlightAmount);
        Class keyFill = objc_lookUpClass("CASDFKeyFillHighlightEffect");
        if (hasMethod(keyFill, "setKeyAmount:", "v24@0:8d16"))
          origKeyFillKeyAmount = replaceMethod(keyFill, "setKeyAmount:", hookedKeyFillKeyAmount);
        if (hasMethod(keyFill, "setFillAmount:", "v24@0:8d16"))
          origKeyFillFillAmount = replaceMethod(keyFill, "setFillAmount:", hookedKeyFillFillAmount);
      }
    }

    if (gConfig.freezeClock) {
      Class clockIcon = objc_lookUpClass("SBHClockApplicationIconImageView");
      if (hasMethod(clockIcon, "_shouldAnimateClock", "B16@0:8") &&
          hasMethod(clockIcon, "_resetDisplayLink", "v16@0:8") &&
          hasMethod(clockIcon, "_resetTickTimer", "v16@0:8") &&
          hasMethod(clockIcon, "displayLink", "@16@0:8") &&
          hasMethod(clockIcon, "setDisplayLink:", "v24@0:8@16") &&
          hasMethod(clockIcon, "tickTimer", "@16@0:8") &&
          hasMethod(clockIcon, "setTickTimer:", "v24@0:8@16") &&
          hasMethod(clockIcon, "updateUnanimated", "v16@0:8") &&
          hasMethod(clockIcon, "window", "@16@0:8")) {
        selDisplayLink = sel_registerName("displayLink");
        selSetDisplayLink = sel_registerName("setDisplayLink:");
        selTickTimer = sel_registerName("tickTimer");
        selSetTickTimer = sel_registerName("setTickTimer:");
        selInvalidate = sel_registerName("invalidate");
        selUpdateUnanimated = sel_registerName("updateUnanimated");
        selWindow = sel_registerName("window");
        replaceMethod(clockIcon, "_shouldAnimateClock", hookedShouldAnimateClock);
        replaceMethod(clockIcon, "_resetDisplayLink", hookedResetDisplayLink);
        replaceMethod(clockIcon, "_resetTickTimer", hookedResetTickTimer);
      }
    }
  }
}
