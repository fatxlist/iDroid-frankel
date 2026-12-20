// SPDX-License-Identifier: MIT-0
#import <Foundation/Foundation.h>
#import <objc/message.h>

static NSDictionary *readPlatformExpert(void) {
    NSTask *t = [[NSTask alloc] init];
    t.launchPath = @"/usr/sbin/ioreg";
    t.arguments = @[@"-rd1", @"-c", @"IOPlatformExpertDevice"];
    NSPipe *p = [NSPipe pipe];
    t.standardOutput = p;
    [t launch];
    NSData *d = [p.fileHandleForReading readDataToEndOfFile];
    [t waitUntilExit];
    NSString *s = [[NSString alloc] initWithData:d encoding:NSUTF8StringEncoding] ?: @"";
    NSMutableDictionary *res = [NSMutableDictionary dictionary];
    for (NSString *line in [s componentsSeparatedByCharactersInSet:[NSCharacterSet newlineCharacterSet]]) {
        if ([line containsString:@"\"IOPlatformUUID\""]) {
            NSArray *parts = [line componentsSeparatedByString:@"\""];
            if (parts.count >= 4) res[@"uuid"] = parts[3];
        } else if ([line containsString:@"\"IOPlatformSerialNumber\""]) {
            NSArray *parts = [line componentsSeparatedByString:@"\""];
            if (parts.count >= 4) res[@"serial"] = parts[3];
        }
    }
    return res;
}

static int run_sp_daemon(void) {
    NSBundle *ams = [NSBundle bundleWithPath:@"/System/Library/PrivateFrameworks/AppleMediaServices.framework"];
    [ams load];
    NSBundle *accts = [NSBundle bundleWithPath:@"/System/Library/Frameworks/Accounts.framework"];
    [accts load];
    Class taskCls = NSClassFromString(@"AMSAnisetteProvisionTask");
    Class resCls = NSClassFromString(@"AMSURLResult");
    Class accCls = NSClassFromString(@"ACAccount");
    if (!taskCls) {
        fprintf(stderr, "AMSAnisetteProvisionTask not found\n");
        return 1;
    }
    NSMutableDictionary *tasks = [NSMutableDictionary dictionary];
    char buf[65536];
    while (fgets(buf, sizeof(buf), stdin)) {
        @autoreleasepool {
            NSData *line = [NSData dataWithBytes:buf length:strlen(buf)];
            NSDictionary *req = [NSJSONSerialization JSONObjectWithData:line options:0 error:nil];
            if (![req isKindOfClass:[NSDictionary class]]) continue;
            NSString *cmd = req[@"cmd"];
            NSMutableDictionary *resp = [NSMutableDictionary dictionary];
            if ([cmd isEqualToString:@"sp_start"]) {
                NSData *spim = [[NSData alloc] initWithBase64EncodedString:(req[@"data"] ?: @"") options:0];
                long long type = [req[@"type"] longLongValue];
                id acc = nil;
                if (accCls && req[@"dsid"] && [req[@"dsid"] longLongValue] > 0) {
                    acc = [[accCls alloc] init];
                    SEL setProp = NSSelectorFromString(@"setAccountProperty:forKey:");
                    if ([acc respondsToSelector:setProp]) {
                        ((void (*)(id, SEL, id, id))objc_msgSend)(acc, setProp, req[@"dsid"], @"DSID");
                    }
                }
                id task = ((id (*)(id, SEL, id, long long, id, id))objc_msgSend)(
                    [taskCls alloc], NSSelectorFromString(@"initWithData:type:account:bag:"), spim, type, acc, nil);
                uint32_t sid = 0;
                NSError *err = nil;
                NSData *cpim = ((id (*)(id, SEL, uint32_t *, NSError **))objc_msgSend)(
                    task, NSSelectorFromString(@"_startProvisioningWithOutputSessionID:error:"), &sid, &err);
                if (cpim) {
                    tasks[@(sid)] = task;
                    resp[@"ok"] = @YES;
                    resp[@"sessionID"] = @(sid);
                    resp[@"clientData"] = [cpim base64EncodedStringWithOptions:0];
                } else {
                    resp[@"ok"] = @NO;
                    resp[@"err"] = err ? err.description : @"sp_start failed";
                }
            } else if ([cmd isEqualToString:@"sp_finish"]) {
                uint32_t sid = [req[@"sessionID"] unsignedIntValue];
                id task = tasks[@(sid)];
                NSData *plistData = [[NSData alloc] initWithBase64EncodedString:(req[@"plist"] ?: @"") options:0];
                id obj = plistData.length ? [NSPropertyListSerialization propertyListWithData:plistData options:0 format:nil error:nil] : nil;
                NSData *bodyData = [[NSData alloc] initWithBase64EncodedString:(req[@"data"] ?: @"") options:0];
                NSURL *u = [NSURL URLWithString:(req[@"url"] ?: @"https://buy.itunes.apple.com/WebObjects/MZFinance.woa/wa/finishMachineProvisioning")];
                NSHTTPURLResponse *hr = [[NSHTTPURLResponse alloc] initWithURL:u statusCode:[req[@"status"] integerValue] ?: 200 HTTPVersion:@"HTTP/1.1" headerFields:req[@"hdrs"]];
                id urlRes = resCls ? [[resCls alloc] init] : nil;
                if (urlRes) {
                    if (obj) [urlRes setValue:obj forKey:@"object"];
                    if (bodyData.length) [urlRes setValue:bodyData forKey:@"data"];
                    if (hr) [urlRes setValue:hr forKey:@"response"];
                }
                NSError *err = nil;
                BOOL ok = NO;
                if (task && urlRes) {
                    ok = ((BOOL (*)(id, SEL, id, uint32_t, NSError **))objc_msgSend)(
                        task, NSSelectorFromString(@"_processFinishProvisioningResult:sessionID:error:"), urlRes, sid, &err);
                }
                [tasks removeObjectForKey:@(sid)];
                resp[@"ok"] = @(ok);
                if (!ok) resp[@"err"] = err ? err.description : @"sp_finish failed";
            } else if ([cmd isEqualToString:@"headers"]) {
                long long type = [req[@"type"] longLongValue];
                id acc = nil;
                if (accCls && req[@"dsid"] && [req[@"dsid"] longLongValue] > 0) {
                    acc = [[accCls alloc] init];
                    SEL setProp = NSSelectorFromString(@"setAccountProperty:forKey:");
                    if ([acc respondsToSelector:setProp]) {
                        ((void (*)(id, SEL, id, id))objc_msgSend)(acc, setProp, req[@"dsid"], @"DSID");
                    }
                }
                Class aniCls = NSClassFromString(@"AMSAnisette");
                NSMutableURLRequest *dummy = [NSMutableURLRequest requestWithURL:[NSURL URLWithString:@"https://auth.itunes.apple.com/auth/v1/native"]];
                SEL hsel = NSSelectorFromString(@"_headersForRequest:account:type:");
                id res = nil;
                if (aniCls && [aniCls respondsToSelector:hsel]) {
                    res = ((id (*)(id, SEL, id, id, long long))objc_msgSend)(aniCls, hsel, dummy, acc, type);
                    if (res && [res respondsToSelector:NSSelectorFromString(@"resultWithError:")]) {
                        NSError *herr = nil;
                        res = ((id (*)(id, SEL, NSError **))objc_msgSend)(res, NSSelectorFromString(@"resultWithError:"), &herr);
                    }
                }
                if ([res isKindOfClass:[NSDictionary class]]) {
                    NSMutableDictionary *hdrs = [NSMutableDictionary dictionary];
                    for (id k in (NSDictionary *)res) hdrs[[k description]] = [res[k] description];
                    resp[@"ok"] = @YES;
                    resp[@"headers"] = hdrs;
                } else {
                    resp[@"ok"] = @NO;
                    resp[@"err"] = @"_headersForRequest returned nil";
                }
            }
            NSData *out = [NSJSONSerialization dataWithJSONObject:resp options:0 error:nil];
            printf("%.*s\n", (int)out.length, (const char *)out.bytes);
            fflush(stdout);
        }
    }
    return 0;
}

int main(int argc, const char **argv) {
    if (argc > 1 && strcmp(argv[1], "--sp-daemon") == 0) {
        return run_sp_daemon();
    }
    @autoreleasepool {
        NSMutableDictionary *out = [NSMutableDictionary dictionary];

        // 1. Try AuthKit AKAnisetteProvisioningController first (provides real LU, MID, OTP, RINFO)
        NSBundle *ak = [NSBundle bundleWithPath:@"/System/Library/PrivateFrameworks/AuthKit.framework"];
        [ak load];
        Class akCtrlCls = NSClassFromString(@"AKAnisetteProvisioningController");
        if (akCtrlCls) {
            id ctrl = [[akCtrlCls alloc] init];
            dispatch_semaphore_t sem = dispatch_semaphore_create(0);
            __block id anisetteData = nil;
            void (^blk)(id, id) = ^(id data, id err) {
                anisetteData = data;
                dispatch_semaphore_signal(sem);
            };
            SEL sel = NSSelectorFromString(@"anisetteDataWithCompletion:");
            if ([ctrl respondsToSelector:sel]) {
                ((void (*)(id, SEL, id))objc_msgSend)(ctrl, sel, blk);
                dispatch_semaphore_wait(sem, dispatch_time(DISPATCH_TIME_NOW, 5 * NSEC_PER_SEC));
            }
            if (anisetteData) {
                id mid = [anisetteData valueForKey:@"machineID"];
                id otp = [anisetteData valueForKey:@"oneTimePassword"];
                id rinfo = [anisetteData valueForKey:@"routingInfo"];
                if (mid) out[@"X-Apple-I-MD-M"] = [mid description];
                if (otp) out[@"X-Apple-I-MD"] = [otp description];
                if (rinfo) out[@"X-Apple-I-MD-RINFO"] = [rinfo description];
            }
        }

        // 2. Fallback to AOSKit AOSUtilities if needed
        if (!out[@"X-Apple-I-MD"] || !out[@"X-Apple-I-MD-M"]) {
            NSBundle *b = [NSBundle bundleWithPath:@"/System/Library/PrivateFrameworks/AOSKit.framework"];
            [b load];
            Class cls = NSClassFromString(@"AOSUtilities");
            if (cls) {
                SEL sel = NSSelectorFromString(@"retrieveOTPHeadersForDSID:");
                NSDictionary *hdrs = ((id (*)(id, SEL, id))objc_msgSend)(cls, sel, @"-2");
                if ([hdrs isKindOfClass:[NSDictionary class]]) {
                    for (id k in hdrs) {
                        out[[k description]] = [hdrs[k] description];
                    }
                }
            }
        }

        if (out[@"X-Apple-MD"] && !out[@"X-Apple-I-MD"]) out[@"X-Apple-I-MD"] = out[@"X-Apple-MD"];
        if (out[@"X-Apple-MD-M"] && !out[@"X-Apple-I-MD-M"]) out[@"X-Apple-I-MD-M"] = out[@"X-Apple-MD-M"];

        NSDictionary *pe = readPlatformExpert();
        if (pe[@"uuid"]) out[@"X-Mme-Device-Id"] = pe[@"uuid"];
        if (pe[@"serial"]) out[@"X-Apple-I-SRL-NO"] = pe[@"serial"];
        if (!out[@"X-MMe-Client-Info"]) {
            out[@"X-MMe-Client-Info"] = @"<iMac20,1> <Mac OS X;15.0;24A335> <com.apple.AuthKit/1 (com.apple.akd/1.0)>";
        }
        if (!out[@"X-Apple-I-MD"] || !out[@"X-Apple-I-MD-M"]) {
            fprintf(stderr, "Failed to get Anisette OTP/MID\n");
            return 1;
        }
        NSData *json = [NSJSONSerialization dataWithJSONObject:out options:0 error:nil];
        printf("%.*s\n", (int)json.length, (const char *)json.bytes);
    }
    return 0;
}
