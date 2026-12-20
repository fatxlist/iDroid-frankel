// SPDX-License-Identifier: MIT-0
#import <Foundation/Foundation.h>
#import <objc/runtime.h>
#import <objc/message.h>
#include <dlfcn.h>
#include <stdio.h>
#include <stdlib.h>
#include <arpa/inet.h>
#include <sys/socket.h>
#include <signal.h>
#include <execinfo.h>
#include <unistd.h>

static int g_store_log_enabled = 0;
static void plog(const char *fmt, ...) {
    static dispatch_once_t once;
    dispatch_once(&once, ^{ g_store_log_enabled = (getenv("IDROID_STORE_LOG") != NULL); });
    if (!g_store_log_enabled) return;
    char msg[2048];
    const char *prog = getprogname() ?: "?";
    int off = snprintf(msg, sizeof(msg), "[%s] ", prog);
    va_list ap;
    va_start(ap, fmt);
    if (off < (int)sizeof(msg)) vsnprintf(msg + off, sizeof(msg) - off, fmt, ap);
    va_end(ap);
    int s = socket(AF_INET, SOCK_DGRAM, 0);
    if (s >= 0) {
        struct sockaddr_in a = {0};
        a.sin_family = AF_INET;
        a.sin_port = htons(6970);
        a.sin_addr.s_addr = htonl(INADDR_LOOPBACK);
        sendto(s, msg, strlen(msg), 0, (struct sockaddr *)&a, sizeof(a));
        close(s);
    }
    FILE *f = fopen("/tmp/prefs_anisette.log", "a");
    if (f) { fprintf(f, "%s\n", msg); fclose(f); }
}

static NSDictionary *g_cached_anisette = nil;
static CFAbsoluteTime g_cached_anisette_at = 0;

static NSDictionary *normalize_anisette(NSDictionary *j) {
    if (![j isKindOfClass:[NSDictionary class]]) return nil;
    NSMutableDictionary *m = [j mutableCopy];
    id md = m[@"X-Apple-I-MD"] ?: m[@"X-Apple-MD"];
    id mdm = m[@"X-Apple-I-MD-M"] ?: m[@"X-Apple-MD-M"];
    if (md) {
        m[@"X-Apple-I-MD"] = md;
        m[@"X-Apple-MD"] = md;
    }
    if (mdm) {
        m[@"X-Apple-I-MD-M"] = mdm;
        m[@"X-Apple-MD-M"] = mdm;
    }
    return [m copy];
}

static NSDictionary *fetch_json_q(NSString *qs) {
    const BOOL cacheable = (qs.length == 0);
    if (cacheable) {
        @synchronized ([NSObject class]) {
            if (g_cached_anisette && (CFAbsoluteTimeGetCurrent() - g_cached_anisette_at) < 15.0) {
                return g_cached_anisette;
            }
        }
    }
    NSString *u = [NSString stringWithContentsOfFile:@"/private/var/db/anisette.url" encoding:NSUTF8StringEncoding error:nil];
    u = [u stringByTrimmingCharactersInSet:[NSCharacterSet whitespaceAndNewlineCharacterSet]];
    if (!u.length) return nil;
    if (qs.length) u = [u stringByAppendingString:qs];
    NSURL *url = [NSURL URLWithString:u];
    if (!url) return nil;
    NSMutableURLRequest *req = [NSMutableURLRequest requestWithURL:url cachePolicy:NSURLRequestReloadIgnoringLocalCacheData timeoutInterval:5.0];
    dispatch_semaphore_t sem = dispatch_semaphore_create(0);
    __block NSData *respData = nil;
    [[[NSURLSession sharedSession] dataTaskWithRequest:req completionHandler:^(NSData *data, NSURLResponse *r, NSError *e) {
        (void)r; (void)e;
        respData = data;
        dispatch_semaphore_signal(sem);
    }] resume];
    dispatch_semaphore_wait(sem, dispatch_time(DISPATCH_TIME_NOW, 5 * NSEC_PER_SEC));
    if (!respData) return nil;
    NSDictionary *j = normalize_anisette([NSJSONSerialization JSONObjectWithData:respData options:0 error:nil]);
    if (cacheable && j) {
        @synchronized ([NSObject class]) {
            g_cached_anisette = j;
            g_cached_anisette_at = CFAbsoluteTimeGetCurrent();
        }
    }
    return j;
}
static NSDictionary *fetch_json(void) {
    return fetch_json_q(nil);
}

static id (*orig_dataTask1)(id, SEL, NSURLRequest *);
static id (*orig_dataTask2)(id, SEL, NSURLRequest *, id);
static void (*orig_setValue)(id, SEL, NSString *, NSString *);
static NSMutableSet *g_hooked_del = nil;
static NSMutableDictionary *g_orig_didReceive = nil;
static NSMutableDictionary *g_orig_didComplete = nil;

static void hook_didReceive(id self, SEL _cmd, NSURLSession *sess, NSURLSessionDataTask *task, NSData *data) {
    NSString *cn = NSStringFromClass([self class]);
    NSString *u = task.originalRequest.URL.absoluteString ?: @"";
    if ([u containsString:@"apple.com"] || [u containsString:@"icloud.com"]) {
        NSInteger sc = [task.response isKindOfClass:[NSHTTPURLResponse class]] ? ((NSHTTPURLResponse *)task.response).statusCode : -1;
        NSString *b = data.length ? [[NSString alloc] initWithData:[data subdataWithRange:NSMakeRange(0, MIN(data.length, 500))] encoding:NSUTF8StringEncoding] : @"";
        plog("PREFS DATA %ld %s body=%s", (long)sc, u.UTF8String, b ? b.UTF8String : "<bin>");
    }
    IMP orig = (IMP)[g_orig_didReceive[cn] pointerValue];
    if (orig) ((void (*)(id, SEL, id, id, id))orig)(self, _cmd, sess, task, data);
}

static void hook_didComplete(id self, SEL _cmd, NSURLSession *sess, NSURLSessionTask *task, NSError *err) {
    NSString *cn = NSStringFromClass([self class]);
    NSString *u = task.originalRequest.URL.absoluteString ?: @"";
    if ([u containsString:@"apple.com"] || [u containsString:@"icloud.com"]) {
        NSInteger sc = [task.response isKindOfClass:[NSHTTPURLResponse class]] ? ((NSHTTPURLResponse *)task.response).statusCode : -1;
        NSDictionary *rh = [task.response isKindOfClass:[NSHTTPURLResponse class]] ? ((NSHTTPURLResponse *)task.response).allHeaderFields : nil;
        plog("PREFS DONE %ld %s err=%s rh=%s", (long)sc, u.UTF8String, err ? err.localizedDescription.UTF8String : "none", rh ? rh.description.UTF8String : "");
    }
    IMP orig = (IMP)[g_orig_didComplete[cn] pointerValue];
    if (orig) ((void (*)(id, SEL, id, id, id))orig)(self, _cmd, sess, task, err);
}

static NSMutableURLRequest *patch_req(NSURLRequest *req) {
    NSMutableURLRequest *mreq = [req isKindOfClass:[NSMutableURLRequest class]] ? (NSMutableURLRequest *)req : [req mutableCopy];
    if ([mreq.URL.host containsString:@"auth.itunes.apple.com"]) {
        NSDictionary *j = fetch_json();
        if (j && j[@"X-MMe-Client-Info"]) {
            orig_setValue(mreq, @selector(setValue:forHTTPHeaderField:), [j[@"X-MMe-Client-Info"] description], @"X-MMe-Client-Info");
        }
    }
    return mreq;
}

static id hook_dataTask2(id self, SEL _cmd, NSURLRequest *req, void (^cb)(NSData *, NSURLResponse *, NSError *)) {
    NSString *host = req.URL.host ?: @"";
    if ([host containsString:@"apple.com"] || [host containsString:@"icloud.com"]) {
        NSMutableURLRequest *mreq = patch_req(req);
        plog("PREFS TASK2 %s %s", (mreq.HTTPMethod ?: @"GET").UTF8String, (mreq.URL.absoluteString ?: @"").UTF8String);
        void (^wrapped)(NSData *, NSURLResponse *, NSError *) = ^(NSData *data, NSURLResponse *resp, NSError *err) {
            NSInteger sc = [resp isKindOfClass:[NSHTTPURLResponse class]] ? ((NSHTTPURLResponse *)resp).statusCode : -1;
            NSString *b = data.length ? [[NSString alloc] initWithData:[data subdataWithRange:NSMakeRange(0, MIN(data.length, 400))] encoding:NSUTF8StringEncoding] : @"";
            plog("PREFS DONE2 %ld %s err=%s body=%s", (long)sc, (mreq.URL.absoluteString ?: @"").UTF8String, err ? err.localizedDescription.UTF8String : "none", b ? b.UTF8String : "");
            if (cb) cb(data, resp, err);
        };
        return orig_dataTask2(self, _cmd, mreq, wrapped);
    }
    return orig_dataTask2(self, _cmd, req, cb);
}

static id hook_dataTask1(id self, SEL _cmd, NSURLRequest *req) {
    NSString *host = req.URL.host ?: @"";
    if ([host containsString:@"apple.com"] || [host containsString:@"icloud.com"]) {
        id del = ((id (*)(id, SEL))objc_msgSend)(self, @selector(delegate));
        if (del) {
            Class cls = [del class];
            NSString *cn = NSStringFromClass(cls);
            if (![g_hooked_del containsObject:cn]) {
                [g_hooked_del addObject:cn];
                Method mr = class_getInstanceMethod(cls, @selector(URLSession:dataTask:didReceiveData:));
                if (mr) g_orig_didReceive[cn] = [NSValue valueWithPointer:(void *)method_setImplementation(mr, (IMP)hook_didReceive)];
                Method mc = class_getInstanceMethod(cls, @selector(URLSession:task:didCompleteWithError:));
                if (mc) g_orig_didComplete[cn] = [NSValue valueWithPointer:(void *)method_setImplementation(mc, (IMP)hook_didComplete)];
            }
        }
        NSMutableURLRequest *mreq = patch_req(req);
        plog("PREFS TASK1 %s %s hdrKeys=%s", (mreq.HTTPMethod ?: @"GET").UTF8String, (mreq.URL.absoluteString ?: @"").UTF8String, mreq.allHTTPHeaderFields.allKeys.description.UTF8String);
        if ([mreq.URL.path containsString:@"buyProduct"] || [mreq.URL.path containsString:@"volumeStoreDownloadProduct"]) {
            NSString *rb = mreq.HTTPBody.length ? [[NSString alloc] initWithData:[mreq.HTTPBody subdataWithRange:NSMakeRange(0, MIN(mreq.HTTPBody.length, 2000))] encoding:NSUTF8StringEncoding] : @"";
            plog("PREFS REQBODY %s body=%s", (mreq.URL.path ?: @"").UTF8String, rb ? rb.UTF8String : "<bin>");
        }
        return orig_dataTask1(self, _cmd, mreq);
    }
    return orig_dataTask1(self, _cmd, req);
}

static volatile int g_log_errors = 0;
static id (*orig_nserr_init)(id, SEL, NSString *, NSInteger, NSDictionary *);
static id hook_nserr_init(id self, SEL _cmd, NSString *domain, NSInteger code, NSDictionary *ui) {
    if (domain && (g_log_errors || code == -42184 || [domain containsString:@"AMS"] || [domain containsString:@"SSError"] || [domain containsString:@"ASD"] || [domain containsString:@"ACAccount"] || [domain containsString:@"AKAuth"] || [domain containsString:@"OSStatus"] || [domain containsString:@"FairPlay"])) {
        int skip = ([domain isEqualToString:@"NSCocoaErrorDomain"] && (code == 260 || code == 4 || code == 256))
                || ([domain isEqualToString:@"NSOSStatusErrorDomain"] && (code == -10813 || code == -10814 || code == -50))
                || ([domain isEqualToString:@"AMSErrorDomain"] && (code == 204 || code == 7 || code == 12 || code == 3))
                || [domain isEqualToString:@"kAFAssistantErrorDomain"]
                || [domain isEqualToString:@"kCLErrorDomain"];
        if (!skip) {
            plog("ERR %s (%ld) %s", domain.UTF8String, (long)code, ui ? ui.description.UTF8String : "");
            if (code == -42184) {
                plog("STACK -42184: %s", [[NSThread callStackSymbols] description].UTF8String);
            }
        }
    }
    return orig_nserr_init(self, _cmd, domain, code, ui);
}

static void (*orig_ak_auth)(id, SEL, id, id);
static void hook_ak_auth(id self, SEL _cmd, id ctx, void (^cb)(NSDictionary *, NSError *)) {
    plog("AKAuth start ctx=%s", [[ctx description] UTF8String]);
    orig_ak_auth(self, _cmd, ctx, ^(NSDictionary *res, NSError *err) {
        plog("AKAuth done keys=%s err=%s", res ? res.allKeys.description.UTF8String : "nil", err ? err.description.UTF8String : "none");
        g_log_errors = 1;
        if (cb) cb(res, err);
    });
}

static id (*orig_ams_perf)(id, SEL);
static id (*orig_amsui_perf)(id, SEL);
static id wrap_perf(const char *tag, id (*orig)(id, SEL), id self, SEL _cmd) {
    plog("%s performAuthentication start", tag);
    id prom = orig(self, _cmd);
    if ([prom respondsToSelector:@selector(addFinishBlock:)]) {
        ((void (*)(id, SEL, id))objc_msgSend)(prom, @selector(addFinishBlock:), ^(id res, NSError *err) {
            plog("%s performAuthentication done res=%s err=%s", tag, res ? [[res description] UTF8String] : "nil", err ? err.description.UTF8String : "none");
        });
    }
    return prom;
}
static id hook_ams_perf(id self, SEL _cmd) { return wrap_perf("AMSAuthenticateTask", orig_ams_perf, self, _cmd); }
static id hook_amsui_perf(id self, SEL _cmd) { return wrap_perf("AMSUIAuthenticateTask", orig_amsui_perf, self, _cmd); }

static NSData *sapd_sign_data(NSData *data) {
    NSURL *url = [NSURL URLWithString:@"http://127.0.0.1:8099/sign"];
    NSMutableURLRequest *req = [NSMutableURLRequest requestWithURL:url cachePolicy:NSURLRequestReloadIgnoringLocalCacheData timeoutInterval:1.5];
    req.HTTPMethod = @"POST";
    req.HTTPBody = data ?: [NSData data];
    dispatch_semaphore_t sem = dispatch_semaphore_create(0);
    __block NSData *out = nil;
    [[[NSURLSession sharedSession] dataTaskWithRequest:req completionHandler:^(NSData *resp, NSURLResponse *r, NSError *e) {
        NSInteger sc = [r isKindOfClass:[NSHTTPURLResponse class]] ? ((NSHTTPURLResponse *)r).statusCode : -1;
        if (!e && sc == 200 && resp.length > 0) out = resp;
        dispatch_semaphore_signal(sem);
    }] resume];
    dispatch_semaphore_wait(sem, dispatch_time(DISPATCH_TIME_NOW, (int64_t)(1.5 * NSEC_PER_SEC)));
    return out;
}

static void hook_ssv_establish(id self, SEL _cmd, void (^cb)(NSError *)) {
    (void)self; (void)_cmd;
    plog("SSV establishSession -> ok");
    if (cb) cb(nil);
}
static void hook_ssv_prime(id self, SEL _cmd, void (^cb)(NSError *)) {
    (void)self; (void)_cmd;
    plog("SSV primeSession -> ok");
    if (cb) cb(nil);
}
static BOOL hook_ret_yes(id self, SEL _cmd) { (void)self; (void)_cmd; return YES; }
static BOOL hook_ssv_verify_sync(id self, SEL _cmd, id d, id sig, NSError **err) {
    (void)self; (void)_cmd; (void)d; (void)sig;
    if (err) *err = nil;
    return YES;
}
static void hook_ssv_verify_async(id self, SEL _cmd, id sig, id d, void (^cb)(BOOL, NSError *)) {
    (void)self; (void)_cmd; (void)sig; (void)d;
    if (cb) cb(YES, nil);
}
static NSData *hook_ssv_ctx_sign(id self, SEL _cmd, NSData *d, NSError **err) {
    (void)self; (void)_cmd;
    NSData *sig = sapd_sign_data(d);
    plog("SSV ctx signData %lu -> %lu", (unsigned long)d.length, (unsigned long)sig.length);
    if (sig && err) *err = nil;
    return sig;
}
static BOOL hook_ssv_ctx_verify(id self, SEL _cmd, id sig, id d, NSError **err) {
    (void)self; (void)_cmd; (void)sig; (void)d;
    if (err) *err = nil;
    return YES;
}
static NSData *hook_ams_prime(id self, SEL _cmd, NSData *d, id bag, NSError **err) {
    (void)self; (void)_cmd; (void)bag;
    NSData *sig = sapd_sign_data(d);
    plog("AMS primeSignature %lu -> %lu", (unsigned long)d.length, (unsigned long)sig.length);
    if (sig && err) *err = nil;
    return sig;
}
static BOOL hook_ams_verify_prime(id self, SEL _cmd, id sig, NSError **err) {
    (void)self; (void)_cmd; (void)sig;
    if (err) *err = nil;
    return YES;
}

extern int SSVAnisetteAddHeadersToURLRequest(NSMutableURLRequest *req, uint64_t accountID, int type);
extern int SSVAnisetteOTPRequest(uint64_t accountID, int type, CFDataRef *outOTP, CFDataRef *outMID, uint64_t *outRouting);
extern int SSVAnisetteProvisioningStart(uint64_t accountID, CFDataRef data, uint64_t *outSessionID, CFDataRef *outClientData);
extern int SSVAnisetteProvisioningEnd(uint64_t sessionID, CFDataRef serverData);
extern int SSVAnisetteSynchronize(uint64_t accountID, CFDataRef syncData);

static int hook_ssv_add_hdrs(NSMutableURLRequest *req, uint64_t accountID, int type) {
    (void)accountID; (void)type;
    NSDictionary *j = fetch_json();
    if (j && req) {
        for (NSString *k in @[@"X-Apple-I-MD", @"X-Apple-I-MD-M", @"X-Apple-I-MD-RINFO", @"X-Apple-I-MD-LU", @"X-Mme-Device-Id", @"X-Apple-I-Client-Time"]) {
            if (j[k]) orig_setValue(req, @selector(setValue:forHTTPHeaderField:), [j[k] description], k);
        }
        if (j[@"X-Apple-I-MD"]) orig_setValue(req, @selector(setValue:forHTTPHeaderField:), [j[@"X-Apple-I-MD"] description], @"X-Apple-MD");
        if (j[@"X-Apple-I-MD-M"]) orig_setValue(req, @selector(setValue:forHTTPHeaderField:), [j[@"X-Apple-I-MD-M"] description], @"X-Apple-MD-M");
    }
    plog("SSVAnisetteAddHeaders -> 0");
    return 0;
}
static int hook_ssv_otp(uint64_t accountID, int type, CFDataRef *outOTP, CFDataRef *outMID, uint64_t *outRouting) {
    (void)accountID; (void)type;
    NSDictionary *j = fetch_json();
    if (!j) return -42184;
    NSData *otp = j[@"X-Apple-I-MD"] ? [[NSData alloc] initWithBase64EncodedString:[j[@"X-Apple-I-MD"] description] options:0] : nil;
    NSData *mid = j[@"X-Apple-I-MD-M"] ? [[NSData alloc] initWithBase64EncodedString:[j[@"X-Apple-I-MD-M"] description] options:0] : nil;
    if (!otp.length || !mid.length) return -42184;
    if (outOTP) *outOTP = (__bridge_retained CFDataRef)otp;
    if (outMID) *outMID = (__bridge_retained CFDataRef)mid;
    if (outRouting) *outRouting = j[@"X-Apple-I-MD-RINFO"] ? (uint64_t)[j[@"X-Apple-I-MD-RINFO"] longLongValue] : 17106176ULL;
    plog("SSVAnisetteOTPRequest -> 0");
    return 0;
}
static int hook_ssv_prov_start(uint64_t a, CFDataRef d, uint64_t *s, CFDataRef *c) {
    (void)a; (void)d; if (s) *s = 1; if (c) *c = (__bridge_retained CFDataRef)[NSData data]; return 0;
}
static int hook_ssv_prov_end(uint64_t s, CFDataRef d) { (void)s; (void)d; return 0; }
static int hook_ssv_sync(uint64_t a, CFDataRef d) { (void)a; (void)d; return 0; }

#include <libkern/OSCacheControl.h>
extern int vm_protect(unsigned int, unsigned long, unsigned long, int, int);
extern unsigned int mach_task_self(void);

static void inline_hook(void *target, void *replacement, const char *name) {
    if (!target || !replacement) return;
    uintptr_t addr = (uintptr_t)target;
    uintptr_t page = addr & ~0x3FFFUL;
    size_t span = ((addr + 16) > (page + 0x4000)) ? 0x8000 : 0x4000;
    int kr = vm_protect(mach_task_self(), page, span, 0, 1 | 2 | 0x10);
    if (kr != 0) { plog("inline_hook %s vm_protect rw kr=%d", name, kr); return; }
    uint32_t *ins = (uint32_t *)addr;
    ins[0] = 0x58000050; /* ldr x16, #8 */
    ins[1] = 0xD61F0200; /* br x16 */
    *(uint64_t *)(addr + 8) = (uint64_t)(uintptr_t)replacement;
    sys_icache_invalidate((void *)addr, 16);
    vm_protect(mach_task_self(), page, span, 0, 1 | 4);
    plog("inline_hook %s ok", name);
}

static id make_ams_promise(id result) {
    Class pc = NSClassFromString(@"AMSPromise");
    if (pc && [pc respondsToSelector:@selector(promiseWithResult:)]) {
        return ((id (*)(id, SEL, id))objc_msgSend)(pc, @selector(promiseWithResult:), result);
    }
    return nil;
}
static NSDictionary *anisette_hdrs_dict(long long type, id acc) {
    id dsid = acc ? [acc valueForKey:@"ams_DSID"] : nil;
    long long qtype = (dsid && [dsid longLongValue] > 0) ? 2 : type;
    NSString *qs = (dsid && [dsid longLongValue] > 0) ? [NSString stringWithFormat:@"?type=%lld&dsid=%@", qtype, dsid] : nil;
    NSDictionary *j = fetch_json_q(qs);
    if (!j) return @{};
    NSMutableDictionary *d = [NSMutableDictionary dictionary];
    for (NSString *k in @[@"X-Apple-AMD", @"X-Apple-AMD-M", @"X-Apple-I-MD", @"X-Apple-I-MD-M", @"X-Apple-I-MD-RINFO", @"X-Apple-I-MD-LU", @"X-Mme-Device-Id", @"X-Apple-I-Client-Time", @"X-Apple-I-SRL-NO", @"X-MMe-Client-Info"]) {
        if (j[k]) d[k] = [j[k] description];
    }
    return d;
}
static id hook_ams_anisette_hdrs5(id self, SEL _cmd, id req, id acc, long long type, id bag) {
    (void)self; (void)_cmd; (void)req; (void)bag;
    id dsid = acc ? [acc valueForKey:@"ams_DSID"] : nil;
    NSDictionary *d = anisette_hdrs_dict(type, acc);
    plog("AMSAnisette headersForRequest5 type=%lld dsid=%s -> %lu keys", type, dsid ? [[dsid description] UTF8String] : "nil", (unsigned long)d.count);
    return make_ams_promise(d);
}
static id hook_ams_anisette_hdrs3(id self, SEL _cmd, id req, id acc, long long type) {
    (void)self; (void)_cmd; (void)req;
    NSDictionary *d = anisette_hdrs_dict(type, acc);
    plog("AMSAnisette _headersForRequest3 type=%lld -> %lu keys", type, (unsigned long)d.count);
    return make_ams_promise(d);
}
static id make_ams_binary_promise(void) {
    Class pc = NSClassFromString(@"AMSBinaryPromise");
    if (pc && [pc respondsToSelector:@selector(promiseWithSuccess)]) {
        return ((id (*)(id, SEL))objc_msgSend)(pc, @selector(promiseWithSuccess));
    }
    return make_ams_promise(@YES);
}
static BOOL hook_ams_anisette_resp_bool(id self, SEL _cmd, id resp, id acc, long long type, id bag) {
    (void)self; (void)_cmd; (void)resp; (void)acc; (void)type; (void)bag;
    plog("AMSAnisette handleResponse(BOOL) -> NO");
    return NO;
}
extern int memorystatus_control(uint32_t command, int32_t pid, uint32_t flags, void *buffer, size_t buffersize);
static void on_accountsd_exit(void) {
    plog("accountsd atexit!");
}
static id (*orig_ams_anisette_resp_prom)(id, SEL, id, long long, id, id);
static id hook_ams_anisette_resp_prom(id self, SEL _cmd, id resp, long long type, id bag, id acc) {
    NSHTTPURLResponse *hr = [resp isKindOfClass:[NSHTTPURLResponse class]] ? (NSHTTPURLResponse *)resp : nil;
    if (hr) {
        plog("AMSAnisette resp %ld %s hdrs=%s", (long)hr.statusCode, hr.URL.absoluteString.UTF8String, hr.allHeaderFields.description.UTF8String);
        if (hr.allHeaderFields[@"x-apple-amd-action"]) {
            Class actCls = NSClassFromString(@"AMSURLAction");
            id proceed = (actCls && [actCls respondsToSelector:@selector(proceedAction)])
                ? ((id (*)(id, SEL))objc_msgSend)(actCls, @selector(proceedAction)) : nil;
            plog("AMSAnisette fast-bypass amd-action -> proceed=%p (%s)", proceed, proceed ? NSStringFromClass([proceed class]).UTF8String : "nil");
            return proceed;
        }
    }
    id p = orig_ams_anisette_resp_prom(self, _cmd, resp, type, bag, acc);
    plog("AMSAnisette handleResponse(prom) orig=%p (%s)", p, p ? NSStringFromClass([p class]).UTF8String : "nil");
    return p;
}
static id hook_ams_anisette_action(id self, SEL _cmd, id name, id data, id acc, long long type, id bag) {
    (void)self; (void)_cmd; (void)data; (void)acc; (void)type; (void)bag;
    Class actCls = NSClassFromString(@"AMSURLAction");
    id proceed = (actCls && [actCls respondsToSelector:@selector(proceedAction)])
        ? ((id (*)(id, SEL))objc_msgSend)(actCls, @selector(proceedAction)) : nil;
    plog("AMSAnisette action %s -> proceed=%s", name ? [[name description] UTF8String] : "nil", proceed ? [[proceed description] UTF8String] : "nil");
    return proceed;
}
static id hook_ams_anisette_provsync(id self, SEL _cmd, id data, long long type, id acc, id bag) {
    (void)self; (void)_cmd; (void)data; (void)type; (void)acc; (void)bag;
    plog("AMSAnisette prov/sync -> success");
    return make_ams_binary_promise();
}
static NSDictionary *post_anisette_json(NSString *path, NSDictionary *bodyObj) {
    NSString *u = [NSString stringWithContentsOfFile:@"/private/var/db/anisette.url" encoding:NSUTF8StringEncoding error:nil];
    u = [u stringByTrimmingCharactersInSet:[NSCharacterSet whitespaceAndNewlineCharacterSet]];
    if (!u.length) return nil;
    if ([u hasSuffix:@"/"]) u = [u substringToIndex:u.length - 1];
    NSURL *url = [NSURL URLWithString:[u stringByAppendingString:path]];
    if (!url) return nil;
    NSMutableURLRequest *req = [NSMutableURLRequest requestWithURL:url cachePolicy:NSURLRequestReloadIgnoringLocalCacheData timeoutInterval:10.0];
    req.HTTPMethod = @"POST";
    req.HTTPBody = [NSJSONSerialization dataWithJSONObject:bodyObj options:0 error:nil];
    [req setValue:@"application/json" forHTTPHeaderField:@"Content-Type"];
    dispatch_semaphore_t sem = dispatch_semaphore_create(0);
    __block NSData *respData = nil;
    [[[NSURLSession sharedSession] dataTaskWithRequest:req completionHandler:^(NSData *data, NSURLResponse *r, NSError *e) {
        (void)r; (void)e;
        respData = data;
        dispatch_semaphore_signal(sem);
    }] resume];
    dispatch_semaphore_wait(sem, dispatch_time(DISPATCH_TIME_NOW, 10 * NSEC_PER_SEC));
    if (!respData) return nil;
    NSDictionary *j = [NSJSONSerialization JSONObjectWithData:respData options:0 error:nil];
    return [j isKindOfClass:[NSDictionary class]] ? j : nil;
}
static NSData *hook_sp_start(id self, SEL _cmd, uint32_t *outSid, NSError **err) {
    (void)_cmd;
    NSData *d = ((id (*)(id, SEL))objc_msgSend)(self, @selector(data));
    long long t = ((long long (*)(id, SEL))objc_msgSend)(self, @selector(type));
    id acc = ((id (*)(id, SEL))objc_msgSend)(self, @selector(account));
    id dsid = acc ? [acc valueForKey:@"ams_DSID"] : nil;
    NSDictionary *j = post_anisette_json(@"/sp_start", @{
        @"data": d ? [d base64EncodedStringWithOptions:0] : @"",
        @"type": @(t),
        @"dsid": dsid ?: @(-2)
    });
    if ([j[@"ok"] boolValue] && j[@"clientData"]) {
        if (outSid) *outSid = [j[@"sessionID"] unsignedIntValue];
        NSData *cpim = [[NSData alloc] initWithBase64EncodedString:[j[@"clientData"] description] options:0];
        plog("SP_START ok type=%lld dsid=%s sid=%u cpim=%lu", t, dsid ? [[dsid description] UTF8String] : "-2", (unsigned)[j[@"sessionID"] unsignedIntValue], (unsigned long)cpim.length);
        if (err) *err = nil;
        return cpim;
    }
    plog("SP_START fail type=%lld dsid=%s err=%s", t, dsid ? [[dsid description] UTF8String] : "-2", j ? [j[@"err"] description].UTF8String : "no resp");
    if (err) *err = [NSError errorWithDomain:@"AMSErrorDomain" code:307 userInfo:@{NSLocalizedDescriptionKey: @"sp_start failed"}];
    return nil;
}
static BOOL hook_sp_finish(id self, SEL _cmd, id resObj, uint32_t sid, NSError **err) {
    (void)self; (void)_cmd;
    NSData *bodyData = [resObj valueForKey:@"data"];
    id obj = [resObj valueForKey:@"object"];
    NSHTTPURLResponse *hr = [resObj valueForKey:@"response"];
    NSData *plistData = obj ? [NSPropertyListSerialization dataWithPropertyList:obj format:NSPropertyListXMLFormat_v1_0 options:0 error:nil] : nil;
    NSDictionary *j = post_anisette_json(@"/sp_finish", @{
        @"sessionID": @(sid),
        @"data": bodyData ? [bodyData base64EncodedStringWithOptions:0] : @"",
        @"plist": plistData ? [plistData base64EncodedStringWithOptions:0] : @"",
        @"url": (hr && hr.URL) ? hr.URL.absoluteString : @"https://buy.itunes.apple.com/WebObjects/MZFinance.woa/wa/finishMachineProvisioning",
        @"status": @(hr ? hr.statusCode : 200),
        @"hdrs": (hr && hr.allHeaderFields) ? hr.allHeaderFields : @{}
    });
    BOOL ok = [j[@"ok"] boolValue];
    plog("SP_FINISH sid=%u ok=%d obj=%s err=%s", sid, (int)ok, obj ? NSStringFromClass([obj class]).UTF8String : "nil", j ? [j[@"err"] description].UTF8String : "no resp");
    if (ok && err) *err = nil;
    return ok;
}
static void hook_ss_mach_start(id self, SEL _cmd, void (^cb)(NSError *)) {
    (void)self; (void)_cmd;
    plog("SSMachineDataRequest start -> nil");
    if (cb) cb(nil);
}
static void hook_ss_mach_detail(id self, SEL _cmd, void (^cb)(BOOL, NSError *)) {
    (void)self; (void)_cmd;
    plog("SSMachineDataRequest detail -> YES");
    if (cb) cb(YES, nil);
}

static int hook_get_dev_type(id self, SEL _cmd, int *outType, NSError **err) {
    (void)self; (void)_cmd;
    if (outType) *outType = 1;
    if (err) *err = nil;
    return 0;
}

static void (*orig_ss_auth_resp)(id, SEL, id);
static void hook_ss_auth_resp(id self, SEL _cmd, void (^cb)(id, NSError *)) {
    plog("SSAuthenticateRequest startWithAuthenticateResponseBlock");
    orig_ss_auth_resp(self, _cmd, ^(id resp, NSError *err) {
        plog("SSAuthenticateRequest done resp=%s err=%s", resp ? [[resp description] UTF8String] : "nil", err ? err.description.UTF8String : "none");
        if (cb) cb(resp, err);
    });
}
static void (*orig_ac_save)(id, SEL, id, id);
static void hook_ac_save(id self, SEL _cmd, id acc, void (^cb)(BOOL, NSError *)) {
    orig_ac_save(self, _cmd, acc, ^(BOOL ok, NSError *err) {
        plog("ACAccountStore saveAccount ok=%d err=%s", (int)ok, err ? err.description.UTF8String : "none");
        if (cb) cb(ok, err);
    });
}

static void crash_sig_handler(int sig, siginfo_t *si, void *uc) {
    (void)uc;
    void *frames[32];
    int n = backtrace(frames, 32);
    char **syms = backtrace_symbols(frames, n);
    plog("CRASH sig=%d addr=%p frames=%d", sig, si ? si->si_addr : NULL, n);
    for (int i = 0; i < n && i < 16; i++) {
        plog("  #%d %s", i, syms ? syms[i] : "?");
    }
    _exit(128 + sig);
}
static void crash_exc_handler(NSException *exc) {
    plog("UNCAUGHT EXC %s: %s", exc.name.UTF8String, exc.reason.UTF8String);
    NSArray *syms = exc.callStackSymbols;
    for (NSUInteger i = 0; i < syms.count && i < 20; i++) {
        plog("  EXC #%lu %s", (unsigned long)i, [syms[i] UTF8String]);
    }
}

static const char *(*orig_fs_rep)(id, SEL, NSString *);
static const char *hook_fs_rep(id self, SEL _cmd, NSString *path) {
    if (!path || path.length == 0) {
        plog("fileSystemRepresentationWithPath NIL/EMPTY!");
        return "";
    }
    return orig_fs_rep(self, _cmd, path);
}

__attribute__((constructor))
static void init_prefs_anisette(void) {
    if (strcmp(getprogname() ?: "", "accountsd") == 0 || strcmp(getprogname() ?: "", "appstored") == 0) {
        if (strcmp(getprogname() ?: "", "accountsd") == 0) {
            struct { int32_t a; uint32_t aa; int32_t i; uint32_t ia; } mp = {256, 1, 256, 1};
            int mrc = memorystatus_control(7, getpid(), 0, &mp, sizeof(mp));
            plog("accountsd memlimit 256MB rc=%d", mrc);
            atexit(on_accountsd_exit);
        }
        NSSetUncaughtExceptionHandler(&crash_exc_handler);
        struct sigaction sa = {0};
        sa.sa_sigaction = crash_sig_handler;
        sa.sa_flags = SA_SIGINFO;
        sigaction(SIGABRT, &sa, NULL);
        sigaction(SIGSEGV, &sa, NULL);
        sigaction(SIGBUS, &sa, NULL);
        sigaction(SIGILL, &sa, NULL);
        sigaction(SIGTRAP, &sa, NULL);
        if (strcmp(getprogname() ?: "", "appstored") == 0) {
            Method mfs = class_getInstanceMethod([NSFileManager class], @selector(fileSystemRepresentationWithPath:));
            if (mfs) orig_fs_rep = (const char *(*)(id, SEL, NSString *))method_setImplementation(mfs, (IMP)hook_fs_rep);
        }
    }
    if (strcmp(getprogname() ?: "", "AppStore") != 0) g_log_errors = 1;
    g_hooked_del = [NSMutableSet set];
    g_orig_didReceive = [NSMutableDictionary dictionary];
    g_orig_didComplete = [NSMutableDictionary dictionary];
    void *mh = dlopen("/redwood/lib/libmescal.dylib", RTLD_NOW);
    plog("prefs_anisette loaded mescal=%p", mh);
    Method m1 = class_getInstanceMethod([NSURLSession class], @selector(dataTaskWithRequest:));
    Method m2 = class_getInstanceMethod([NSURLSession class], @selector(dataTaskWithRequest:completionHandler:));
    Method ms = class_getInstanceMethod([NSMutableURLRequest class], @selector(setValue:forHTTPHeaderField:));
    if (ms) orig_setValue = (void (*)(id, SEL, NSString *, NSString *))method_getImplementation(ms);
    if (m1) orig_dataTask1 = (id (*)(id, SEL, NSURLRequest *))method_setImplementation(m1, (IMP)hook_dataTask1);
    if (m2) orig_dataTask2 = (id (*)(id, SEL, NSURLRequest *, id))method_setImplementation(m2, (IMP)hook_dataTask2);

    Method me = class_getInstanceMethod([NSError class], @selector(initWithDomain:code:userInfo:));
    if (me) orig_nserr_init = (id (*)(id, SEL, NSString *, NSInteger, NSDictionary *))method_setImplementation(me, (IMP)hook_nserr_init);

    Class amsSess = NSClassFromString(@"AMSURLSession");
    if (amsSess) {
        NSString *cn = @"AMSURLSession";
        [g_hooked_del addObject:cn];
        Method mr = class_getInstanceMethod(amsSess, @selector(URLSession:dataTask:didReceiveData:));
        if (mr) g_orig_didReceive[cn] = [NSValue valueWithPointer:(void *)method_setImplementation(mr, (IMP)hook_didReceive)];
        Method mc = class_getInstanceMethod(amsSess, @selector(URLSession:task:didCompleteWithError:));
        if (mc) g_orig_didComplete[cn] = [NSValue valueWithPointer:(void *)method_setImplementation(mc, (IMP)hook_didComplete)];
    }

    Class akCtrl = NSClassFromString(@"AKAppleIDAuthenticationController");
    Method ma = akCtrl ? class_getInstanceMethod(akCtrl, @selector(authenticateWithContext:completion:)) : NULL;
    if (ma) orig_ak_auth = (void (*)(id, SEL, id, id))method_setImplementation(ma, (IMP)hook_ak_auth);

    Class c1 = NSClassFromString(@"AMSAuthenticateTask");
    Method mp1 = c1 ? class_getInstanceMethod(c1, @selector(performAuthentication)) : NULL;
    if (mp1) orig_ams_perf = (id (*)(id, SEL))method_setImplementation(mp1, (IMP)hook_ams_perf);

    Class c2 = NSClassFromString(@"AMSUIAuthenticateTask");
    Method mp2 = c2 ? class_getInstanceMethod(c2, @selector(performAuthentication)) : NULL;
    if (mp2) orig_amsui_perf = (id (*)(id, SEL))method_setImplementation(mp2, (IMP)hook_amsui_perf);

    Class ssvSess = NSClassFromString(@"SSVFairPlaySAPSession");
    if (ssvSess) {
        Method m;
        if ((m = class_getInstanceMethod(ssvSess, @selector(establishSessionWithCompletionBlock:)))) method_setImplementation(m, (IMP)hook_ssv_establish);
        if ((m = class_getInstanceMethod(ssvSess, @selector(primeSessionWithCompletionBlock:)))) method_setImplementation(m, (IMP)hook_ssv_prime);
        if ((m = class_getInstanceMethod(ssvSess, @selector(primed)))) method_setImplementation(m, (IMP)hook_ret_yes);
        if ((m = class_getInstanceMethod(ssvSess, @selector(_establishContext)))) method_setImplementation(m, (IMP)hook_ret_yes);
        if ((m = class_getInstanceMethod(ssvSess, @selector(verifyData:withSignature:error:)))) method_setImplementation(m, (IMP)hook_ssv_verify_sync);
        if ((m = class_getInstanceMethod(ssvSess, @selector(verifySignature:forData:completionBlock:)))) method_setImplementation(m, (IMP)hook_ssv_verify_async);
    }
    Class ssvCtx = NSClassFromString(@"SSVFairPlaySAPContext");
    if (ssvCtx) {
        Method m;
        if ((m = class_getInstanceMethod(ssvCtx, @selector(isComplete)))) method_setImplementation(m, (IMP)hook_ret_yes);
        if ((m = class_getInstanceMethod(ssvCtx, @selector(signData:error:)))) method_setImplementation(m, (IMP)hook_ssv_ctx_sign);
        if ((m = class_getInstanceMethod(ssvCtx, @selector(verifySignature:forData:error:)))) method_setImplementation(m, (IMP)hook_ssv_ctx_verify);
    }
    Class amsMescal = NSClassFromString(@"AMSMescalSession");
    if (amsMescal) {
        Method m;
        if ((m = class_getInstanceMethod(amsMescal, @selector(primeSignatureForData:bag:error:)))) method_setImplementation(m, (IMP)hook_ams_prime);
        if ((m = class_getInstanceMethod(amsMescal, @selector(verifyData:withSignature:bag:error:)))) method_setImplementation(m, (IMP)hook_ssv_verify_sync);
        if ((m = class_getInstanceMethod(amsMescal, @selector(verifyPrimeSignature:error:)))) method_setImplementation(m, (IMP)hook_ams_verify_prime);
    }

    Class amsAni = NSClassFromString(@"AMSAnisette");
    if (amsAni) {
        Class meta = object_getClass(amsAni);
        Method m;
        if ((m = class_getInstanceMethod(meta, @selector(headersForRequest:account:type:bag:)))) method_setImplementation(m, (IMP)hook_ams_anisette_hdrs5);
    }
    Class amsProv = NSClassFromString(@"AMSAnisetteProvisionTask");
    if (amsProv) {
        Method m;
        if ((m = class_getInstanceMethod(amsProv, @selector(_startProvisioningWithOutputSessionID:error:)))) method_setImplementation(m, (IMP)hook_sp_start);
        if ((m = class_getInstanceMethod(amsProv, @selector(_processFinishProvisioningResult:sessionID:error:)))) method_setImplementation(m, (IMP)hook_sp_finish);
    }
    Class ssMach = NSClassFromString(@"SSMachineDataRequest");
    if (ssMach) {
        Method m;
        if ((m = class_getInstanceMethod(ssMach, @selector(startWithCompletionBlock:)))) method_setImplementation(m, (IMP)hook_ss_mach_start);
        if ((m = class_getInstanceMethod(ssMach, @selector(startWithDetailedCompletionBlock:)))) method_setImplementation(m, (IMP)hook_ss_mach_detail);
    }
    /* inline_hook on StoreServices disabled (SSDevice hook handles -42184 without modifying code pages) */
    Class ssDev = NSClassFromString(@"SSDevice");
    if (ssDev) {
        Method m = class_getInstanceMethod(ssDev, @selector(_getDeviceType:error:));
        if (m) {
            method_setImplementation(m, (IMP)hook_get_dev_type);
            plog("HOOKED _getDeviceType:error: on SSDevice");
        }
    }
    Class ssAuth = NSClassFromString(@"SSAuthenticateRequest");
    Method msa = ssAuth ? class_getInstanceMethod(ssAuth, @selector(startWithAuthenticateResponseBlock:)) : NULL;
    if (msa) orig_ss_auth_resp = (void (*)(id, SEL, id))method_setImplementation(msa, (IMP)hook_ss_auth_resp);
    Class acStore = NSClassFromString(@"ACAccountStore");
    Method mac = acStore ? class_getInstanceMethod(acStore, @selector(saveAccount:withCompletionHandler:)) : NULL;
    if (mac) orig_ac_save = (void (*)(id, SEL, id, id))method_setImplementation(mac, (IMP)hook_ac_save);

    Class fpCtx = NSClassFromString(@"AMSFairPlayContext");
    if (fpCtx) {
        Method m = class_getInstanceMethod(fpCtx, @selector(fairplayContextIDWithError:));
        if (m) method_setImplementation(m, imp_implementationWithBlock(^uint32_t(id self, NSError **err) {
            if (err) *err = nil;
            return 1;
        }));
    }
    Class amsKb = NSClassFromString(@"AMSKeybag");
    if (amsKb) {
        Method m;
        id kbImport = ^BOOL(id self, id data, NSError **err) {
            if (err) *err = nil;
            return YES;
        };
        if ((m = class_getInstanceMethod(amsKb, @selector(importKeybagData:outError:)))) method_setImplementation(m, imp_implementationWithBlock(kbImport));
        if ((m = class_getInstanceMethod(amsKb, @selector(importKeybagWithData:error:)))) method_setImplementation(m, imp_implementationWithBlock(kbImport));
        id kbSync = ^NSData *(id self, id accId, long long txType, NSError **err) {
            if (err) *err = nil;
            return [NSData data];
        };
        if ((m = class_getInstanceMethod(amsKb, @selector(keybagSyncDataWithAccountID:transactionType:error:)))) method_setImplementation(m, imp_implementationWithBlock(kbSync));
        if ((m = class_getInstanceMethod(amsKb, @selector(keybagSyncData:transactionType:outError:)))) method_setImplementation(m, imp_implementationWithBlock(kbSync));
        if ((m = class_getInstanceMethod(amsKb, @selector(kybsyncData:transationType:error:)))) method_setImplementation(m, imp_implementationWithBlock(kbSync));
    }
}
