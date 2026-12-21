#pragma once
#include "services/sm.h"
#include "kernel/svc.h"

// Single-threaded FSP domain. Avoid newlib TLS/session pools in this freestanding NSO.
static Service fsp, sd;
static char pending[8192];
static unsigned used;
static const char path[0x301] = "/sys-sleep-wifi.log";

static void log_init(void) {
    if (R_FAILED(smGetService(&fsp,"fsp-srv"))) return;
    if (R_FAILED(serviceConvertToDomain(&fsp))) return;
    u64 pid = 0;
    if (R_FAILED(serviceDispatchIn(&fsp,1,pid,.in_send_pid=true)))
        serviceClose(&fsp);
}

static void record(const char *action, Result rc) {
    if (used + 128 > sizeof pending) used = 0;
    char *p = pending + used;
    u64 ms = svcGetSystemTick()/19200;
    *p++ = '[';
    char digits[20];
    unsigned count = 0;
    do { digits[count++] = '0'+ms%10; ms/=10; } while (ms);
    while (count) *p++ = digits[--count];
    *p++='m'; *p++='s'; *p++=']'; *p++=' ';
    const char *status = R_FAILED(rc) ? " ERROR rc=0x" : " OK rc=0x";
    while (*action) *p++ = *action++;
    while (*status) *p++ = *status++;
    for (int i=28; i>=0; i-=4) *p++ = "0123456789ABCDEF"[(rc>>i)&15];
    *p++ = '\n';
    used = p - pending;
}

#define PATH_ARGS .buffer_attrs={SfBufferAttr_HipcPointer|SfBufferAttr_In}, \
                  .buffers={{path,sizeof path}}
static Result open_log(Service *file) {
    const u32 mode = 6; // write + append
    return serviceDispatchIn(&sd,8,mode,PATH_ARGS,.out_num_objects=1,.out_objects=file);
}

static void flush_log(void) {
    if (!used || !serviceIsActive(&fsp)) return;
    if (!serviceIsActive(&sd) &&
        R_FAILED(serviceDispatch(&fsp,18,.out_num_objects=1,.out_objects=&sd))) return;
    Service file = {0};
    Result rc = open_log(&file);
    if (R_VALUE(rc) == 0x202) { // FS PathNotFound
        struct { u64 options, size; } create = {0,0};
        rc = serviceDispatchIn(&sd,0,create,PATH_ARGS);
        if (R_SUCCEEDED(rc)) rc = open_log(&file);
    }
    if (R_FAILED(rc)) return;
    u64 offset = 0;
    rc = serviceDispatchOut(&file,4,offset);
    if (R_SUCCEEDED(rc) && offset > 1024*1024-used) {
        offset = 0;
        rc = serviceDispatchIn(&file,3,offset);
    }
    if (R_SUCCEEDED(rc)) {
        const struct { u32 flush,pad; u64 offset,size; } write = {1,0,offset,used};
        rc = serviceDispatchIn(&file,1,write,
            .buffer_attrs={SfBufferAttr_HipcMapAlias|SfBufferAttr_In|SfBufferAttr_HipcMapTransferAllowsNonSecure},
            .buffers={{pending,used}});
        if (R_SUCCEEDED(rc)) used = 0;
    }
    serviceClose(&file);
}
#undef PATH_ARGS
