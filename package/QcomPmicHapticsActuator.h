/* SPDX-License-Identifier: BSD-2-Clause-Patent */
/* Pure-kernel Actuator operations bridge matching NativeIOA2Audio's NativeIOA2ActuatorOps ABI
 * (start, reset_cancel, enqueue_sample, cancel) so iOS 27 CoreHaptics / Actuator drives PM8550B
 * LRA 100% in kernel space without any userspace haptics daemon. */
#ifndef QCOM_PMIC_HAPTICS_ACTUATOR_H
#define QCOM_PMIC_HAPTICS_ACTUATOR_H

#include <stdint.h>
#include "FuxiHapticsCore.h"

#ifdef __cplusplus
extern "C" {
#endif

/* Exact ABI layout matching struct NativeIOA2ActuatorOps. */
typedef struct QcomPmicHapticsActuatorOps {
    void *ctx;
    int (*start)(void *ctx);
    void (*reset_cancel)(void *ctx);
    void (*enqueue_sample)(void *ctx, uint8_t amplitude);
    void (*cancel)(void *ctx);
} QcomPmicHapticsActuatorOps;

enum {
    QCOM_HAP_ACTUATOR_DEFAULT_HOLD_MS = 24u,
    QCOM_HAP_ACTUATOR_TAP_BUCKETS = 6u,   /* 46 ms: iOS's envelope comes in steps of 7.7 ms */
    QCOM_HAP_ACTUATOR_TAIL_BUCKETS = 16u,  /* 123 ms: what is still there then is a vibration of its own */
};

/* salami: iOS's taps are pulses of a few steps, over before a stream at 1.7 V has moved this motor (phone, 2026-12-29: only the ringtone and
 * a 1 s vibration were felt). With play_tap set, a pulse that ends or falls below a quarter of its peak within TAP_BUCKETS steps becomes one of the
 * motor's own taps, as strong as its peak; its decay is dropped. Longer ones are streamed, from that point on. */
typedef enum { QCOM_HAP_IDLE, QCOM_HAP_ATTACK, QCOM_HAP_STREAM, QCOM_HAP_TAIL } qcom_hap_phase_t;

typedef struct QcomPmicHapticsActuator {
    fuxi_hap_dev_t *dev;
    int (*is_ready)(void *sink_ctx);
    int (*set_stream)(void *sink_ctx, uint32_t amp, uint32_t duration_ms);
    int (*play_tap)(void *sink_ctx, uint32_t strength_milli);   /* or NULL: everything is streamed */
    void *sink_ctx;
    uint32_t hold_ms;
    qcom_hap_phase_t phase;
    uint32_t steps, peak, low;
    volatile uint32_t taps;
    volatile uint32_t cancelled;
    volatile uint32_t started;
    volatile uint32_t samples_enqueued;
    volatile uint32_t samples_dropped;
    volatile uint32_t cancels;
} QcomPmicHapticsActuator;

static inline void qcom_pmic_haptics_actuator_init_dev(QcomPmicHapticsActuator *act, fuxi_hap_dev_t *dev) {
    if (!act) return;
    act->dev = dev;
    act->is_ready = NULL;
    act->set_stream = NULL;
    act->play_tap = NULL;
    act->phase = QCOM_HAP_IDLE;
    act->steps = act->peak = act->low = 0u;
    act->taps = 0u;
    act->sink_ctx = NULL;
    act->hold_ms = QCOM_HAP_ACTUATOR_DEFAULT_HOLD_MS;
    act->cancelled = 0u;
    act->started = 0u;
    act->samples_enqueued = 0u;
    act->samples_dropped = 0u;
    act->cancels = 0u;
}

static inline void qcom_pmic_haptics_actuator_init_sink(QcomPmicHapticsActuator *act,
                                                        int (*is_ready)(void *),
                                                        int (*set_stream)(void *, uint32_t, uint32_t),
                                                        void *sink_ctx,
                                                        uint32_t hold_ms) {
    if (!act) return;
    act->dev = NULL;
    act->is_ready = is_ready;
    act->set_stream = set_stream;
    act->play_tap = NULL;
    act->phase = QCOM_HAP_IDLE;
    act->steps = act->peak = act->low = 0u;
    act->taps = 0u;
    act->sink_ctx = sink_ctx;
    act->hold_ms = hold_ms ? hold_ms : QCOM_HAP_ACTUATOR_DEFAULT_HOLD_MS;
    act->cancelled = 0u;
    act->started = 0u;
    act->samples_enqueued = 0u;
    act->samples_dropped = 0u;
    act->cancels = 0u;
}

static inline int qcom_pmic_haptics_actuator_start_cb(void *ctx) {
    QcomPmicHapticsActuator *act = (QcomPmicHapticsActuator *)ctx;
    if (!act) return -22;
    if (act->is_ready) {
        if (!act->is_ready(act->sink_ctx)) return -19;
    } else if (!act->dev || !act->dev->initialized) {
        return -19;
    }
    __atomic_store_n(&act->cancelled, 0u, __ATOMIC_RELEASE);
    __atomic_store_n(&act->started, 1u, __ATOMIC_RELEASE);
    return 0;
}

static inline void qcom_pmic_haptics_actuator_reset_cancel_cb(void *ctx) {
    QcomPmicHapticsActuator *act = (QcomPmicHapticsActuator *)ctx;
    if (!act) return;
    __atomic_store_n(&act->cancelled, 0u, __ATOMIC_RELEASE);
}

static inline void qcom_pmic_haptics_actuator_tap(QcomPmicHapticsActuator *act) {
    act->taps += 1u;
    (void)act->play_tap(act->sink_ctx, 300u + act->peak * 700u / FUXI_HAP_MAX_SINE_AMP);
}

/* 1: this step belongs to a tap or its decay, nothing to stream. */
static inline int qcom_pmic_haptics_actuator_shape(QcomPmicHapticsActuator *act, uint32_t amp) {
    if (act->phase == QCOM_HAP_STREAM) {
        if (amp == 0u) act->phase = QCOM_HAP_IDLE;
        return 0;
    }
    if (act->phase == QCOM_HAP_ATTACK) {
        if (amp * 4u < act->peak || amp == 0u) {
            qcom_pmic_haptics_actuator_tap(act);
            act->phase = amp ? QCOM_HAP_TAIL : QCOM_HAP_IDLE;
            act->low = amp;
            act->steps = 0u;
            return 1;
        }
        if (amp > act->peak) act->peak = amp;
        if (++act->steps <= QCOM_HAP_ACTUATOR_TAP_BUCKETS) return 1;
        act->phase = QCOM_HAP_STREAM;
        return 0;
    }
    if (amp == 0u) {
        act->phase = QCOM_HAP_IDLE;
        return 1;
    }
    if (act->phase == QCOM_HAP_TAIL && (amp < 8u || amp < act->low * 2u)) {
        if (amp < act->low) act->low = amp;
        if (++act->steps <= QCOM_HAP_ACTUATOR_TAIL_BUCKETS) return 1;
        act->phase = QCOM_HAP_STREAM;
        return 0;
    }
    act->phase = QCOM_HAP_ATTACK;
    act->steps = 1u;
    act->peak = amp;
    return 1;
}

static inline void qcom_pmic_haptics_actuator_enqueue_cb(void *ctx, uint8_t amplitude) {
    QcomPmicHapticsActuator *act = (QcomPmicHapticsActuator *)ctx;
    if (!act || !__atomic_load_n(&act->started, __ATOMIC_ACQUIRE)) return;
    if (__atomic_load_n(&act->cancelled, __ATOMIC_ACQUIRE)) {
        __atomic_fetch_add(&act->samples_dropped, 1u, __ATOMIC_RELAXED);
        return;
    }
    if (amplitude > FUXI_HAP_MAX_SINE_AMP) amplitude = FUXI_HAP_MAX_SINE_AMP;
    __atomic_fetch_add(&act->samples_enqueued, 1u, __ATOMIC_RELAXED);
    if (act->play_tap && qcom_pmic_haptics_actuator_shape(act, amplitude)) return;
    if (act->set_stream) {
        (void)act->set_stream(act->sink_ctx, amplitude, amplitude ? act->hold_ms : 0u);
    } else if (act->dev) {
        if (amplitude == 0u) (void)fuxi_hap_stream_stop(act->dev);
        else (void)fuxi_hap_stream_start_or_update(act->dev, amplitude);
    }
}

static inline void qcom_pmic_haptics_actuator_cancel_cb(void *ctx) {
    QcomPmicHapticsActuator *act = (QcomPmicHapticsActuator *)ctx;
    if (!act) return;
    __atomic_store_n(&act->cancelled, 1u, __ATOMIC_RELEASE);
    __atomic_fetch_add(&act->cancels, 1u, __ATOMIC_RELAXED);
    const qcom_hap_phase_t phase = act->phase;
    act->phase = QCOM_HAP_IDLE;
    if (act->play_tap && phase == QCOM_HAP_ATTACK) {   /* iOS closed the device right behind a tap: it was still to be played */
        qcom_pmic_haptics_actuator_tap(act);
        return;
    }
    if (act->set_stream) {
        (void)act->set_stream(act->sink_ctx, 0u, 0u);
    } else if (act->dev) {
        (void)fuxi_hap_stream_stop(act->dev);
    }
}

static inline QcomPmicHapticsActuatorOps qcom_pmic_haptics_actuator_make_ops(QcomPmicHapticsActuator *act) {
    QcomPmicHapticsActuatorOps ops;
    ops.ctx = act;
    ops.start = qcom_pmic_haptics_actuator_start_cb;
    ops.reset_cancel = qcom_pmic_haptics_actuator_reset_cancel_cb;
    ops.enqueue_sample = qcom_pmic_haptics_actuator_enqueue_cb;
    ops.cancel = qcom_pmic_haptics_actuator_cancel_cb;
    return ops;
}

/* Kernel probe exported singleton ops pointer for NativeIOA2Config::actuator_ops. */
const QcomPmicHapticsActuatorOps *qcom_pmic_haptics_actuator_ops(void);

#ifdef __cplusplus
}
#endif

#endif /* QCOM_PMIC_HAPTICS_ACTUATOR_H */
