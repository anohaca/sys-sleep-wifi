#include "internal.h"
#include "logger.h"
#include "services/lbl.h"
#include "services/omm.h"
#include "services/sm.h"
#include "services/nifm.h"
#include "services/psc.h"
#include "runtime/hosversion.h"
#include "kernel/svc.h"

void *memcpy(void *dst, const void *src, size_t n) {
    for (size_t i=0; i<n; i++) ((u8*)dst)[i] = ((const u8*)src)[i];
    return dst;
}
void *memset(void *dst, int c, size_t n) {
    for (size_t i=0; i<n; i++) ((u8*)dst)[i] = c;
    return dst;
}

// Preserve one snapshot across all background wake/sleep transitions.
static bool guarded, original_on, saw_panel_on, suspended;
static unsigned lit_samples, attempts;
static bool snapshot;
static int last_panel = -1;
static Result last_read_error;

static void set_wifi(bool on, const char *action) {
    Result rc = nifmSetWirelessCommunicationEnabled(on);
    record(action,rc);
    bool actual;
    rc = nifmIsWirelessCommunicationEnabled(&actual);
    record(R_FAILED(rc) ? "VERIFY read" : actual ? "VERIFY wifi=on" : "VERIFY wifi=off",rc);
}

static void keep_off(void) {
    guarded = true;
    bool enabled;
    Result rc = nifmIsWirelessCommunicationEnabled(&enabled);
    if (R_FAILED(rc)) {
        if (last_read_error != rc) record("GUARD read",rc);
        last_read_error = rc;
        return;
    }
    last_read_error = 0;
    if (!snapshot) {
        snapshot = true;
        original_on = enabled;
        record(enabled ? "SNAPSHOT wifi=on" : "SNAPSHOT wifi=off",0);
        if (enabled) set_wifi(false,"SLEEP disable");
    } else if (enabled) set_wifi(false,"GUARD re-disable");
}

static void sample_panel(void) {
    LblBacklightSwitchStatus panel;
    Result rc = lblGetBacklightSwitchStatus(&panel);
    int current = R_FAILED(rc) ? -2 : (int)panel;
    if (current != last_panel) {
        record(current == 0 ? "PANEL off" : current == 1 ? "PANEL on" :
               current == 2 ? "PANEL enabling" : current == 3 ? "PANEL disabling" :
               "PANEL unknown",rc);
        last_panel = current;
    }
    if (current != LblBacklightSwitchStatus_Enabled) {
        lit_samples = 0;
        if (!guarded && saw_panel_on && current == LblBacklightSwitchStatus_Disabled) {
            OmmOperationMode mode;
            rc = ommGetOperationMode(&mode);
            if (R_FAILED(rc) || mode != OmmOperationMode_Handheld) {
                record("PANEL docked-or-unknown skip",rc);
                saw_panel_on = false;
                return;
            }
            keep_off();
        } else if (guarded) keep_off();
        return;
    }
    saw_panel_on = true;
    if (!guarded) return;
    if (lit_samples < 2) lit_samples++;
    if (lit_samples < 2) {
        keep_off();
        return;
    }
    if (!snapshot) {
        record("LIT missing-snapshot",last_read_error);
        guarded = snapshot = false;
        attempts = 0;
        return;
    }
    bool actual;
    rc = nifmIsWirelessCommunicationEnabled(&actual);
    if (attempts >= 9 && (R_FAILED(rc) || actual != original_on)) {
        record("LIT retry-limit stop",rc);
        guarded = snapshot = false;
        attempts = 0;
        return;
    }
    if (R_FAILED(rc)) { attempts++; record("LIT read",rc); return; }
    if (actual != original_on) {
        attempts++;
        set_wifi(original_on,original_on ? "LIT restore-on" : "LIT restore-off");
        return; // verify again at next sample
    }
    record(actual ? "LIT confirmed wifi=on" : "LIT confirmed wifi=off",0);
    guarded = snapshot = false;
    attempts = 0;
}

void run(Handle thread) {
    getThreadVars()->handle = thread;
    getThreadVars()->magic = THREADVARS_MAGIC;
    // Minimum ABI for NIFM CreateGeneralService and PSC AcknowledgeEx.
    hosversionSet(MAKEHOSVERSION(5,1,0));
    if (R_FAILED(smInitialize())) return;
    log_init();
    record("START sm",0);
    Result rc = nifmInitialize(NifmServiceType_System);
    record("START nifm",rc);
    if (R_SUCCEEDED(rc)) {
        rc = pscmInitialize();
        record("START psc",rc);
    }
    if (R_SUCCEEDED(rc)) {
        rc = lblInitialize();
        record("START lbl",rc);
    }
    if (R_SUCCEEDED(rc)) {
        rc = ommInitialize();
        record("START omm",rc);
    }
    smExit();
    flush_log();
    if (R_FAILED(rc)) return;
    PscPmModule pm = {0};
    const u32 dependencies[] = {PscPmModuleId_Nifm, PscPmModuleId_Fs, PscPmModuleId_Lbl};
    rc = pscmGetPmModule(&pm, (PscPmModuleId)126, dependencies, 3, false);
    record("START register",rc);
    flush_log();
    if (R_FAILED(rc)) return;
    const char *stage;
    for (;;) {
        stage = "PSC wait";
        u64 timeout = suspended ? UINT64_MAX : guarded ? 250000000 : 1000000000;
        rc = svcWaitSynchronizationSingle(pm.event.revent,timeout);
        if (!suspended && R_VALUE(rc) == KERNELRESULT(TimedOut)) {
            sample_panel();
            flush_log();
            continue;
        }
        if (R_VALUE(rc) == KERNELRESULT(Cancelled)) continue;
        if (R_FAILED(rc)) break;
        stage = "PSC clear";
        if (R_FAILED(rc = eventClear(&pm.event))) break;
        PscPmState state;
        stage = "PSC request";
        if (R_FAILED(rc = pscPmModuleGetRequest(&pm, &state, NULL))) break;
        record(state == PscPmState_ReadySleep ? "PSC ReadySleep" :
               state == PscPmState_ReadySleepCritical ? "PSC ReadySleepCritical" :
               state == PscPmState_ReadyAwakenCritical ? "PSC ReadyAwakenCritical" :
               state == PscPmState_ReadyAwaken ? "PSC ReadyAwaken" :
               state == PscPmState_Awake ? "PSC Awake" :
               state == PscPmState_ReadyShutdown ? "PSC ReadyShutdown" : "PSC unknown",0);
        lit_samples = 0;
        if (state == PscPmState_ReadySleep) {
            suspended = true;
            saw_panel_on = false;
            keep_off();
        }
        if (state == PscPmState_ReadyShutdown || state == PscPmState_ReadySleepCritical)
            suspended = true;
        stage = "PSC ack";
        if (R_FAILED(rc = pscPmModuleAcknowledge(&pm,state))) break;
        if (state == PscPmState_Awake || state == PscPmState_ReadyAwaken) {
            suspended = false;
            last_panel = -1;
            if (guarded) keep_off();
            flush_log();
        }
    }
    record(stage,rc);
    pscPmModuleFinalize(&pm);
    flush_log();
}
size_t strlen(const char *s) { size_t n=0; while(s[n]) n++; return n; }
