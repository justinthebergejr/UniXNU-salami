/* SPDX-License-Identifier: BSD-2-Clause-Patent */
/* Host ASan+UBSan unit test suite for FuxiHapticsCore.h and QcomPmicHapticsActuator.h. */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "../FuxiHapticsCore.h"
#include "../QcomPmicHapticsActuator.h"

static unsigned g_checks = 0;
static unsigned g_fails = 0;

#define CHECK(cond, msg) do { \
    g_checks++; \
    if (!(cond)) { \
        fprintf(stderr, "FAIL [%s:%d]: %s\n", __FILE__, __LINE__, (msg)); \
        g_fails++; \
    } \
} while (0)

typedef struct {
    uint8_t regs[3][256];
    uint32_t write_count;
    uint32_t total_sleep_us;
    uint32_t busy_hpwr_reads;
    uint8_t play_seen_en;
    uint8_t play_last_on;
    uint8_t fault_clr_seen;
} MockPm8550b;

static int mock_read8(void *ctx, fuxi_hap_block_t blk, uint8_t reg, uint8_t *val) {
    MockPm8550b *m = (MockPm8550b *)ctx;
    if (blk == FUXI_HAP_BLK_CFG && reg == FUXI_HAP_CFG_HPWR_INTF && m->busy_hpwr_reads > 0) {
        m->busy_hpwr_reads--;
        *val = 1u;
        return 0;
    }
    *val = m->regs[blk][reg];
    return 0;
}

static int mock_write8(void *ctx, fuxi_hap_block_t blk, uint8_t reg, uint8_t val) {
    MockPm8550b *m = (MockPm8550b *)ctx;
    m->regs[blk][reg] = val;
    m->write_count++;
    if (blk == FUXI_HAP_BLK_CFG && reg == FUXI_HAP_CFG_SPMI_PLAY && (val & FUXI_HAP_PLAY_EN_BIT)) {
        m->play_seen_en = 1u;
        m->play_last_on = val;
    }
    if (blk == FUXI_HAP_BLK_CFG && reg == FUXI_HAP_CFG_FAULT_CLR && val == FUXI_HAP_FAULT_CLR_ALL) {
        m->fault_clr_seen = 1u;
        m->regs[FUXI_HAP_BLK_CFG][FUXI_HAP_CFG_FAULT_STATUS] = 0u;
    }
    return 0;
}

static void mock_sleep_us(void *ctx, uint32_t us) {
    MockPm8550b *m = (MockPm8550b *)ctx;
    m->total_sleep_us += us;
}

typedef struct {
    int ready;
    uint32_t calls;
    uint32_t last_amp;
    uint32_t last_dur_ms;
} MockSink;

static int mock_sink_is_ready(void *ctx) {
    const MockSink *s = (const MockSink *)ctx;
    return s && s->ready ? 1 : 0;
}

static int mock_sink_set_stream(void *ctx, uint32_t amp, uint32_t duration_ms) {
    MockSink *s = (MockSink *)ctx;
    s->calls++;
    s->last_amp = amp;
    s->last_dur_ms = duration_ms;
    return 0;
}

static uint32_t g_taps, g_strength;
static int mock_sink_play_tap(void *ctx, uint32_t strength_milli) {
    (void)ctx;
    g_taps++;
    g_strength = strength_milli;
    return 0;
}

static void init_mock(MockPm8550b *m, fuxi_hap_dev_t *d) {
    memset(m, 0, sizeof *m);
    memset(d, 0, sizeof *d);
    m->regs[FUXI_HAP_BLK_CFG][FUXI_HAP_CFG_REV1] = 0x01u;
    m->regs[FUXI_HAP_BLK_CFG][FUXI_HAP_CFG_REV2] = FUXI_HAP_CFG_V4;
    m->regs[FUXI_HAP_BLK_CFG][FUXI_HAP_CFG_TYPE] = 0x1Bu;
    m->regs[FUXI_HAP_BLK_CFG][FUXI_HAP_CFG_SUBTYPE] = 0x01u;
    m->regs[FUXI_HAP_BLK_CFG][FUXI_HAP_CFG_HW_CONFIG] = FUXI_HAP_HV_DRIVER_BIT;
    m->regs[FUXI_HAP_BLK_CFG][FUXI_HAP_CFG_HPWR_INTF] = FUXI_HAP_HPWR_DISABLED;
    m->regs[FUXI_HAP_BLK_PTN][FUXI_HAP_PTN_REV2] = FUXI_HAP_PTN_V4;
    m->regs[FUXI_HAP_BLK_HBST][FUXI_HAP_HBST_REV1] = 0x02u;
    m->regs[FUXI_HAP_BLK_HBST][FUXI_HAP_HBST_REV2] = 0x00u;
    m->regs[FUXI_HAP_BLK_HBST][FUXI_HAP_HBST_CLAMP] = FUXI_HAP_CLAMP_5V_BIT;

    d->bus.read8 = mock_read8;
    d->bus.write8 = mock_write8;
    d->bus.sleep_us = mock_sleep_us;
    d->bus.ctx = m;
    d->has_hbst = 1u;
}

int main(void) {
    /* 1. dtbo_003.dts LRA tuning constants & encoding helpers. */
    CHECK(FUXI_HAP_LRA_PERIOD_US == 7692u, "lra-period-us == 7692");
    CHECK(FUXI_HAP_LRA_F0_DEFAULT_HZ == 130u, "f0 default == 130 Hz");
    CHECK(FUXI_HAP_LRA_F0_MIN_HZ == 125u && FUXI_HAP_LRA_F0_MAX_HZ == 135u, "f0 range 125..135 Hz");
    CHECK(FUXI_HAP_MIN_VMAX_MV == 1200u && FUXI_HAP_MAX_TAP_VMAX_MV == 3600u, "vmax range 1200..3600 mV");
    CHECK(fuxi_hap_clamp_f0_hz(100u) == 125u && fuxi_hap_clamp_f0_hz(130u) == 130u && fuxi_hap_clamp_f0_hz(250u) == 135u,
          "f0 clamp to 160..185 Hz");
    CHECK(fuxi_hap_f0_hz_to_period_us(130u) == 7692u, "130 Hz -> 7692 us");
    CHECK(fuxi_hap_clamp_vmax_mv(500u) == 1200u && fuxi_hap_clamp_vmax_mv(2400u) == 2400u && fuxi_hap_clamp_vmax_mv(5000u) == 3600u,
          "vmax clamp to 1200..3600 mV");

    CHECK(fuxi_hap_encode_tlra(7692u) == 0x0602u, "7692 us -> 1538 (0x0602)");
    CHECK(fuxi_hap_encode_tlra(6667u) == 0x0535u, "6667 us -> 1333 (0x0535)");
    CHECK(fuxi_hap_encode_tlra(0u) == 1u, "min TLRA clamp");
    CHECK(fuxi_hap_encode_tlra(99999u) == 0x0FFFu, "max TLRA clamp");

    CHECK(fuxi_hap_encode_vmax(1200u, 3600u, 1u, 1u) == 24u, "1200 mV HV = 24 * 50 mV");
    CHECK(fuxi_hap_encode_vmax(9000u, 1200u, 1u, 1u) == 24u, "VMAX capped at cap_mv");
    CHECK(fuxi_hap_encode_vmax(3600u, 3600u, 1u, 1u) == 72u, "3600 mV HV = 72 * 50 mV");
    CHECK(fuxi_hap_encode_vmax(1200u, 1200u, 0u, 0u) == 37u, "1200 mV MV = 37 * 32 mV");

    CHECK(fuxi_hap_clamp_duration_ms(0u) == 10u, "duration min 10 ms");
    CHECK(fuxi_hap_clamp_duration_ms(50u) == 50u, "duration passthrough");
    CHECK(fuxi_hap_clamp_duration_ms(99999u) == 2000u, "duration max 2000 ms");

    CHECK(fuxi_hap_strength_to_amp(0u) == 0u, "strength 0 -> 0");
    CHECK(fuxi_hap_strength_to_amp(1u) == 1u, "strength 1 -> >=1");
    CHECK(fuxi_hap_strength_to_amp(500u) == 64u, "strength 500 -> 64");
    CHECK(fuxi_hap_strength_to_amp(1000u) == 0x7Fu, "strength 1000 -> 0x7F");
    CHECK(fuxi_hap_strength_to_amp(5000u) == 0x7Fu, "strength >1000 clamped to 0x7F");

    /* 2. Reject wrong hardware revision with zero register writes. */
    MockPm8550b m;
    fuxi_hap_dev_t d;
    init_mock(&m, &d);
    m.regs[FUXI_HAP_BLK_CFG][FUXI_HAP_CFG_REV2] = 0x02u;
    CHECK(fuxi_hap_probe_and_init(&d) == -106, "reject non-HAP525_HV revision");
    CHECK(m.write_count == 0u, "zero writes on wrong hardware revision");
    CHECK(d.initialized == 0u, "not marked initialized");
    CHECK(fuxi_hap_play_tap(&d, 800u) == -19, "refuse tap when uninitialized");
    CHECK(fuxi_hap_play_direct(&d, 800u, 50u) == -19, "refuse direct play when uninitialized");

    /* Actuator ops must refuse start while uninitialized. */
    QcomPmicHapticsActuator act;
    qcom_pmic_haptics_actuator_init_dev(&act, &d);
    QcomPmicHapticsActuatorOps ops = qcom_pmic_haptics_actuator_make_ops(&act);
    CHECK(ops.start(ops.ctx) == -19, "actuator start fails when device uninitialized");

    /* 3. Full Xiaomi 13 HAP525_HV init verification. */
    init_mock(&m, &d);
    CHECK(fuxi_hap_probe_and_init(&d) == 0, "HAP525_HV probe & init succeeds");
    CHECK(d.initialized == 1u && d.is_hv == 1u && d.clamp_5v == 1u, "flags parsed");
    CHECK(d.lra_f0_hz == 130u && d.lra_period_us == 7692u, "LRA f0 & period recorded");
    CHECK(d.hbst_rev == 0x0002u, "hBoost revision parsed");
    CHECK(m.regs[FUXI_HAP_BLK_CFG][FUXI_HAP_CFG_EN_CTL] == 0u, "idle HAPTICS_EN == 0 after init");
    CHECK(m.regs[FUXI_HAP_BLK_CFG][FUXI_HAP_CFG_SWR_ACCESS] == 0u, "SWR_ACCESS cleared on init");
    CHECK((m.regs[FUXI_HAP_BLK_CFG][FUXI_HAP_CFG_TRIG_PRIORITY] & FUXI_HAP_SWR_IGNORE_BIT) != 0u, "SWR_IGNORE enabled on init");
    CHECK(m.regs[FUXI_HAP_BLK_CFG][FUXI_HAP_CFG_VMAX] == 24u, "init nominal VMAX == 1200 mV (24 * 50 mV)");
    CHECK((m.regs[FUXI_HAP_BLK_CFG][FUXI_HAP_CFG_DRV_WF_SEL] & FUXI_HAP_DRV_WF_MASK) == FUXI_HAP_WF_SINE, "WF_SINE");
    CHECK(m.regs[FUXI_HAP_BLK_CFG][FUXI_HAP_CFG_BRAKE_MODE_CFG] == (FUXI_HAP_BRAKE_OL | FUXI_HAP_WF_SINE), "open-loop brake + SINE");
    CHECK(m.regs[FUXI_HAP_BLK_PTN][FUXI_HAP_PTN_BRAKE_AMP] == 0xFFu &&
          m.regs[FUXI_HAP_BLK_PTN][FUXI_HAP_PTN_BRAKE_AMP + 1] == 0x3Fu &&
          m.regs[FUXI_HAP_BLK_PTN][FUXI_HAP_PTN_BRAKE_AMP + 2] == 0x1Fu &&
          m.regs[FUXI_HAP_BLK_PTN][FUXI_HAP_PTN_BRAKE_AMP + 3] == 0u, "factory brake pattern loaded");
    CHECK(m.regs[FUXI_HAP_BLK_CFG][FUXI_HAP_CFG_TLRA_OL_HIGH] == 0x06u &&
          m.regs[FUXI_HAP_BLK_CFG][FUXI_HAP_CFG_TLRA_OL_LOW] == 0x02u, "LRA 7692 us programmed");
    CHECK(m.regs[FUXI_HAP_BLK_PTN][FUXI_HAP_PTN_PTRN1_TLRA_MSB] == 0x05u &&
          m.regs[FUXI_HAP_BLK_PTN][FUXI_HAP_PTN_PTRN1_TLRA_LSB] == 0x35u, "PATTERN1 6667 us programmed");
    CHECK(m.regs[FUXI_HAP_BLK_PTN][FUXI_HAP_PTN_PTRN1_CFG + 4 * 3 + 1] == 0x01u &&
          m.regs[FUXI_HAP_BLK_PTN][FUXI_HAP_PTN_PTRN1_CFG + 4 * 3 + 2] == 0x7Fu, "effect_0 negative peak sample 0x17f");

    /* 4. Crisp PATTERN1 tap playback + clean shutdown. */
    m.play_seen_en = 0; m.fault_clr_seen = 0; m.total_sleep_us = 0;
    CHECK(fuxi_hap_play_tap(&d, 750u) == 0, "PATTERN1 tap succeeds");
    CHECK(m.fault_clr_seen == 1u, "faults cleared before tap");
    CHECK(m.play_seen_en == 1u && m.play_last_on == (FUXI_HAP_PLAY_EN_BIT | FUXI_HAP_PAT_SRC_PATTERN1), "SPMI_PLAY PATTERN1 triggered");
    CHECK(m.regs[FUXI_HAP_BLK_CFG][FUXI_HAP_CFG_VMAX] == 54u, "750/1000 * 3600 = 2700 mV -> 54 * 50 mV");
    CHECK(fuxi_hap_play_tap(&d, 100u) == 0 && m.regs[FUXI_HAP_BLK_CFG][FUXI_HAP_CFG_VMAX] == 24u,
          "low-strength tap clamped to >= 1200 mV floor");
    CHECK((m.regs[FUXI_HAP_BLK_CFG][FUXI_HAP_CFG_AUTORES_CFG] & FUXI_HAP_AUTORES_EN_BIT) == 0u, "autores disabled for effect_0");
    CHECK(m.regs[FUXI_HAP_BLK_CFG][FUXI_HAP_CFG_SPMI_PLAY] == FUXI_HAP_PAT_SRC_PATTERN1, "PLAY_EN cleared after tap");
    CHECK(m.regs[FUXI_HAP_BLK_CFG][FUXI_HAP_CFG_EN_CTL] == 0u, "HAPTICS_EN == 0 after tap");
    CHECK(d.taps_ok == 2u && d.errors == 0u, "tap counter incremented");

    /* 5. DIRECT_PLAY playback + duration clamp + active braking + clean shutdown. */
    m.play_seen_en = 0; m.total_sleep_us = 0;
    CHECK(fuxi_hap_play_direct(&d, 800u, 5000u) == 0, "DIRECT_PLAY succeeds with clamped duration");
    CHECK(m.play_seen_en == 1u && m.play_last_on == (FUXI_HAP_PLAY_EN_BIT | FUXI_HAP_BRAKE_EN_BIT | FUXI_HAP_PAT_SRC_DIRECT),
          "SPMI_PLAY DIRECT_PLAY + BRAKE triggered");
    CHECK(m.regs[FUXI_HAP_BLK_CFG][FUXI_HAP_CFG_VMAX] == 34u, "DIRECT_PLAY VMAX <= 1720 mV");
    CHECK(m.regs[FUXI_HAP_BLK_PTN][FUXI_HAP_PTN_DIRECT_PLAY] == 102u, "800/1000 -> amp 102 (0x66)");
    CHECK((m.regs[FUXI_HAP_BLK_CFG][FUXI_HAP_CFG_AUTORES_CFG] & FUXI_HAP_AUTORES_EN_BIT) != 0u, "autores enabled for DIRECT_PLAY");
    CHECK(m.total_sleep_us >= 2000000u && m.total_sleep_us < 2050000u, "duration clamped to 2000 ms + brake poll");
    CHECK(m.regs[FUXI_HAP_BLK_CFG][FUXI_HAP_CFG_EN_CTL] == 0u, "HAPTICS_EN == 0 after DIRECT_PLAY");
    CHECK(d.pulses_ok == 1u && d.errors == 0u, "pulse counter incremented");

    /* 6. HPWR settle busy timeout triggers recovery toggle and safe error return. */
    m.busy_hpwr_reads = 20u;
    CHECK(fuxi_hap_play_tap(&d, 500u) == -16, "HPWR busy timeout returns EBUSY");
    CHECK(d.errors == 1u, "error counter incremented");
    CHECK(m.regs[FUXI_HAP_BLK_CFG][FUXI_HAP_CFG_EN_CTL] == 0u, "safe EN=0 after error recovery");

    /* 7. Mid-pulse diagnostic snapshot captures live HPWR/HBOOST/CFG registers. */
    m.regs[FUXI_HAP_BLK_CFG][FUXI_HAP_CFG_HPWR_INTF] = FUXI_HAP_HPWR_READY;
    m.regs[FUXI_HAP_BLK_CFG][FUXI_HAP_CFG_DRV_DUTY_CFG] = 0x10u;
    m.regs[FUXI_HAP_BLK_CFG][FUXI_HAP_CFG_VMAX_HDRM] = 0x14u;
    m.regs[FUXI_HAP_BLK_CFG][FUXI_HAP_CFG_VSET_CFG] = 0x01u;
    m.regs[FUXI_HAP_BLK_CFG][FUXI_HAP_CFG_LRA_IMPEDANCE] = 0x24u;
    m.regs[FUXI_HAP_BLK_CFG][FUXI_HAP_CFG_STATUS_DATA_LSB] = 0x01u;
    m.regs[FUXI_HAP_BLK_CFG][FUXI_HAP_CFG_HPWR_INTF_CTL] = 0x00u;
    m.regs[FUXI_HAP_BLK_HBST][FUXI_HAP_HBST_HW_CTRL_FOLLOW] = 0xE0u;
    m.regs[FUXI_HAP_BLK_HBST][FUXI_HAP_HBST_VREG_EN] = 0x80u;
    m.regs[FUXI_HAP_BLK_HBST][FUXI_HAP_HBST_STATUS4] = 0x01u;
    fuxi_hap_diag_t diag = {0};
    CHECK(fuxi_hap_play_direct_diag(&d, 1000u, 300u, &diag) == 0, "DIRECT_PLAY with mid-pulse diag succeeds");
    CHECK(diag.hpwr_intf == FUXI_HAP_HPWR_READY && diag.en_ctl == FUXI_HAP_EN_BIT, "mid-pulse HPWR ready and EN=1");
    CHECK(diag.spmi_play == (FUXI_HAP_PLAY_EN_BIT | FUXI_HAP_BRAKE_EN_BIT | FUXI_HAP_PAT_SRC_DIRECT), "mid-pulse SPMI_PLAY active");
    CHECK(diag.hbst_follow == 0xE0u && diag.hbst_vreg_en == 0x80u && diag.hbst_status4 == 0x01u, "mid-pulse HBOOST snapshot");
    CHECK(diag.lra_imp == 0x24u && diag.mod_src == 0x01u && diag.ptn_direct == 0x7Fu, "mid-pulse coil & amplitude");

    /* 8. Pure-kernel QcomPmicHapticsActuatorOps bridge (start, enqueue_sample, cancel, reset_cancel). */
    m.regs[FUXI_HAP_BLK_CFG][FUXI_HAP_CFG_HPWR_INTF] = FUXI_HAP_HPWR_DISABLED;
    m.total_sleep_us = 0;
    qcom_pmic_haptics_actuator_init_dev(&act, &d);
    ops = qcom_pmic_haptics_actuator_make_ops(&act);
    CHECK(ops.start(ops.ctx) == 0, "actuator start succeeds on initialized PM8550B");
    ops.enqueue_sample(ops.ctx, 0x40u);
    CHECK(d.streaming == 1u && d.cur_amp == 0x40u && m.regs[FUXI_HAP_BLK_PTN][FUXI_HAP_PTN_DIRECT_PLAY] == 0x40u,
          "actuator enqueue_sample starts stream at 0x40");
    ops.enqueue_sample(ops.ctx, 0xFFu);
    CHECK(d.cur_amp == 0x7Fu && m.regs[FUXI_HAP_BLK_PTN][FUXI_HAP_PTN_DIRECT_PLAY] == 0x7Fu,
          "actuator enqueue_sample clamps >0x7F to 0x7F");
    ops.cancel(ops.ctx);
    CHECK(d.streaming == 0u && m.regs[FUXI_HAP_BLK_CFG][FUXI_HAP_CFG_EN_CTL] == 0u && act.cancelled == 1u,
          "actuator cancel stops LRA and sets cancel latch");
    ops.enqueue_sample(ops.ctx, 0x55u);
    CHECK(d.streaming == 0u && act.samples_dropped == 1u,
          "stale sample dropped while cancel latch is set");
    ops.reset_cancel(ops.ctx);
    CHECK(act.cancelled == 0u, "reset_cancel clears latch");
    ops.enqueue_sample(ops.ctx, 0x55u);
    CHECK(d.streaming == 1u && d.cur_amp == 0x55u, "streaming resumes cleanly after reset_cancel");
    ops.enqueue_sample(ops.ctx, 0u);
    CHECK(d.streaming == 0u && m.regs[FUXI_HAP_BLK_CFG][FUXI_HAP_CFG_EN_CTL] == 0u,
          "zero amplitude stops stream cleanly");

    /* 9. Sink-backed actuator bridge (used by FuxiHapticsProbe early publish). */
    MockSink sink;
    memset(&sink, 0, sizeof sink);
    QcomPmicHapticsActuator sink_act;
    qcom_pmic_haptics_actuator_init_sink(&sink_act, mock_sink_is_ready, mock_sink_set_stream, &sink, 0u);
    QcomPmicHapticsActuatorOps sink_ops = qcom_pmic_haptics_actuator_make_ops(&sink_act);
    CHECK(sink_ops.start(NULL) == -22, "sink actuator start rejects NULL ctx with -EINVAL");
    CHECK(sink_ops.start(sink_ops.ctx) == -19 && sink_act.started == 0u,
          "sink actuator start returns -19 before hardware ready");
    sink.ready = 1;
    CHECK(sink_ops.start(sink_ops.ctx) == 0 && sink_act.started == 1u && sink_act.cancelled == 0u,
          "sink actuator start succeeds immediately once is_ready is true");
    sink_ops.enqueue_sample(sink_ops.ctx, 0x60u);
    CHECK(sink.calls == 1u && sink.last_amp == 0x60u && sink.last_dur_ms == QCOM_HAP_ACTUATOR_DEFAULT_HOLD_MS,
          "sink actuator enqueue forwards amplitude and default hold_ms");
    sink_ops.enqueue_sample(sink_ops.ctx, 0xFFu);
    CHECK(sink.calls == 2u && sink.last_amp == 0x7Fu,
          "sink actuator enqueue clamps >0x7F to 0x7F");
    sink_ops.cancel(sink_ops.ctx);
    CHECK(sink.calls == 3u && sink.last_amp == 0u && sink.last_dur_ms == 0u && sink_act.cancelled == 1u,
          "sink actuator cancel stops stream and latches cancelled");
    sink_ops.enqueue_sample(sink_ops.ctx, 0x30u);
    CHECK(sink.calls == 3u && sink_act.samples_dropped == 1u,
          "sink actuator drops samples while cancelled");
    sink_ops.reset_cancel(sink_ops.ctx);
    sink_ops.enqueue_sample(sink_ops.ctx, 0x30u);
    CHECK(sink.calls == 4u && sink.last_amp == 0x30u && sink.last_dur_ms == QCOM_HAP_ACTUATOR_DEFAULT_HOLD_MS,
          "sink actuator resumes cleanly after reset_cancel");
    CHECK(sink_ops.start(sink_ops.ctx) == 0, "sink actuator start is safely idempotent when ready");

    /* 10. salami: iOS's short pulses are the motor's own taps, longer ones are streamed. */
    memset(&sink, 0, sizeof sink);
    sink.ready = 1;
    qcom_pmic_haptics_actuator_init_sink(&sink_act, mock_sink_is_ready, mock_sink_set_stream, &sink, 0u);
    sink_act.play_tap = mock_sink_play_tap;
    sink_ops = qcom_pmic_haptics_actuator_make_ops(&sink_act);
    (void)sink_ops.start(sink_ops.ctx);
#define FEED(...) do { const uint8_t v[] = {__VA_ARGS__}; for (unsigned i = 0; i < sizeof v; ++i) sink_ops.enqueue_sample(sink_ops.ctx, v[i]); } while (0)
    FEED(0x7F, 0x40, 0);
    CHECK(g_taps == 1u && g_strength == 1000u && sink.calls == 0u, "a short full pulse is one full tap, nothing streamed");
    FEED(20, 0);
    CHECK(g_taps == 2u && g_strength > 300u && g_strength < 500u, "a light one is a lighter tap");
    FEED(0x60, 0x50, 10, 6, 4, 3, 2, 1, 1, 1, 0);
    CHECK(g_taps == 3u && sink.calls == 0u, "its decay is dropped");
    FEED(0x60, 5, 0x60, 5, 0x60, 5, 0);
    CHECK(g_taps == 6u && sink.calls == 0u, "three pulses are three taps");
    FEED(0x50, 0x50, 0x50, 0x50, 0x50, 0x50);
    CHECK(g_taps == 6u && sink.calls == 0u, "still open whether it is a tap");
    FEED(0x50, 0x48);
    CHECK(g_taps == 6u && sink.calls == 2u && sink.last_amp == 0x48u, "a longer one is streamed");
    FEED(0);
    CHECK(g_taps == 6u && sink.calls == 3u && sink.last_amp == 0u, "and stops at its end, without a tap");
    FEED(0x7F, 12);
    for (unsigned i = 0; i < 20u; ++i) FEED(12);
    CHECK(g_taps == 7u && sink.calls > 3u && sink.last_amp == 12u, "a soft vibration right behind a tap is still played");
    FEED(0, 0x40);
    sink_ops.cancel(sink_ops.ctx);
    CHECK(g_taps == 8u, "a tap is played even when iOS closes the device right behind it");
    sink_ops.cancel(sink_ops.ctx);
    CHECK(g_taps == 8u && sink.last_amp == 0u, "a second close only stops the motor");

    if (g_fails) {
        fprintf(stderr, "fuxi_haptics_host: %u/%u FAILED\n", g_fails, g_checks);
        return 1;
    }
    printf("fuxi_haptics_host: PASS (%u checks)\n", g_checks);
    return 0;
}
