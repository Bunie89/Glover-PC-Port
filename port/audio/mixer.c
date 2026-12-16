/*
 * Native C audio DSP engine for the Glover port.
 *
 * Executes the 16 commands libaudio's alAudioFrame emits (the aspMain ABI):
 * ADPCM decode, sample loads/saves, reverb delay buffer operations, pole
 * filter, resampler, envelope mixer, mixer and interleave.  It is a native
 * fixed-point command implementation; there is no RSP instruction fetch,
 * decode or execution, and no emulation layer.  Each command mirrors the
 * arithmetic, saturating accumulator and rounding widths of the SDK audio
 * microcode (lib/ucode/src/aspMain.s is the specification).
 *
 * The 4 KiB DMEM image uses the same constant/workspace/scratch layout as
 * aspMain so the libaudio command list drives it with the same logical
 * DMEM addresses.  All host pointers arrive in Acmd.ptr (widened under
 * GLOVER_PORT); nothing truncates a host pointer to 32 bits.
 */
#include "port_mixer.h"

#include <stdlib.h>
#include <string.h>

typedef struct {
    u16 u[8];
} V8;

struct PortMixer {
    u8  dmem[4096];
    u16 acch[8];
    u16 accm[8];
    u16 accl[8];
    u8  vcol[8];
    u8  vcoh[8];
    u8  vccl[8];
    u8  vcch[8];
    u8  vce[8];
    uintptr_t loop_ptr;
};

/* ---- small helpers ----------------------------------------------------- */

static s16 clamp_s16(s32 v) {
    if (v < -32768) return -32768;
    if (v > 32767) return 32767;
    return (s16)v;
}

static u16 rd16(PortMixer *m, int addr) {
    u16 v;
    addr &= 0xFFF;
    if (addr == 0xFFF) {
        /* Should not occur for aligned DMEM words; wrap high/low bytes. */
        v = (u16)((u16)m->dmem[addr] | ((u16)m->dmem[0] << 8));
        return v;
    }
    memcpy(&v, m->dmem + addr, 2);
    return v;
}

static void wr16(PortMixer *m, int addr, u16 v) {
    addr &= 0xFFF;
    if (addr == 0xFFF) {
        m->dmem[addr] = (u8)v;
        m->dmem[0] = (u8)(v >> 8);
        return;
    }
    memcpy(m->dmem + addr, &v, 2);
}

static s16 rd_s16(PortMixer *m, int addr) { return (s16)rd16(m, addr); }

/* ---- vector register helpers ------------------------------------------ */

static V8 vzero(void) {
    V8 r;
    memset(&r, 0, sizeof(r));
    return r;
}

static V8 vsel(V8 v, int e) {
    V8 r;
    int i;
    e &= 15;
    if (e <= 1) return v;
    if (e < 4) {
        for (i = 0; i < 8; i++) r.u[i] = v.u[((i & ~1) | (e - 2)) & 7];
        return r;
    }
    if (e < 8) {
        int q = e - 4;
        for (i = 0; i < 4; i++) r.u[i] = v.u[q];
        for (i = 4; i < 8; i++) r.u[i] = v.u[4 + q];
        return r;
    }
    {
        u16 s = v.u[e - 8];
        for (i = 0; i < 8; i++) r.u[i] = s;
    }
    return r;
}

#define S(v, n) vsel((v), 8 + (n))
#define Q(v, n) vsel((v), 2 + (n))
#define H(v, n) vsel((v), 4 + (n))

/* ---- 48-bit per-lane accumulator -------------------------------------- */

static u64 acc_get(const PortMixer *m, int i) {
    return ((u64)m->acch[i] << 32) | ((u64)m->accm[i] << 16) | (u64)m->accl[i];
}

static void acc_set(PortMixer *m, int i, u64 value) {
    m->acch[i] = (u16)(value >> 32);
    m->accm[i] = (u16)(value >> 16);
    m->accl[i] = (u16)(value >> 0);
}

static void acc_add(PortMixer *m, int i, s64 value) {
    acc_set(m, i, acc_get(m, i) + (u64)value);
}

static u16 acc_saturate(const PortMixer *m, int i, int slice, u16 neg, u16 pos) {
    s16 h = (s16)m->acch[i];
    if (h < 0) {
        if (m->acch[i] != 0xffff) return neg;
        if ((s16)m->accm[i] >= 0) return neg;
    } else {
        if (m->acch[i] != 0x0000) return pos;
        if ((s16)m->accm[i] < 0) return pos;
    }
    return !slice ? m->accl[i] : m->accm[i];
}

static V8 vand(PortMixer *m, V8 a, V8 b) {
    V8 r;
    int i;
    for (i = 0; i < 8; i++) {
        r.u[i] = a.u[i] & b.u[i];
        m->accl[i] = r.u[i];
    }
    return r;
}

static V8 vxor(PortMixer *m, V8 a, V8 b) {
    V8 r;
    int i;
    for (i = 0; i < 8; i++) {
        r.u[i] = a.u[i] ^ b.u[i];
        m->accl[i] = r.u[i];
    }
    return r;
}

static V8 vadd(PortMixer *m, V8 a, V8 b) {
    V8 r;
    int i;
    for (i = 0; i < 8; i++) {
        s32 sum = (s32)(s16)a.u[i] + (s32)(s16)b.u[i] + (m->vcol[i] ? 1 : 0);
        m->accl[i] = (u16)sum;
        r.u[i] = (u16)clamp_s16(sum);
        m->vcol[i] = 0;
        m->vcoh[i] = 0;
    }
    return r;
}

static V8 vsub(PortMixer *m, V8 a, V8 b) {
    V8 r;
    int i;
    for (i = 0; i < 8; i++) {
        s32 diff = (s32)(s16)a.u[i] - (s32)(s16)b.u[i] - (m->vcol[i] ? 1 : 0);
        m->accl[i] = (u16)diff;
        r.u[i] = (u16)clamp_s16(diff);
        m->vcol[i] = 0;
        m->vcoh[i] = 0;
    }
    return r;
}

static V8 vsubc(PortMixer *m, V8 a, V8 b) {
    V8 r;
    int i;
    for (i = 0; i < 8; i++) {
        u32 res = (u32)a.u[i] - (u32)b.u[i];
        m->accl[i] = (u16)res;
        r.u[i] = (u16)res;
        m->vcol[i] = (u8)((res >> 16) & 1);
        m->vcoh[i] = (u8)(res != 0);
    }
    return r;
}

static V8 vge(PortMixer *m, V8 a, V8 b) {
    V8 r;
    int i;
    for (i = 0; i < 8; i++) {
        s16 x = (s16)a.u[i], y = (s16)b.u[i];
        int cond = (x > y) || (x == y && (!m->vcol[i] || !m->vcoh[i]));
        m->vccl[i] = (u8)cond;
        r.u[i] = cond ? a.u[i] : b.u[i];
        m->accl[i] = r.u[i];
    }
    for (i = 0; i < 8; i++) {
        m->vcch[i] = 0;
        m->vcol[i] = 0;
        m->vcoh[i] = 0;
    }
    return r;
}

static V8 vcl(PortMixer *m, V8 a, V8 b) {
    V8 r;
    int i;
    for (i = 0; i < 8; i++) {
        u16 out;
        if (m->vcol[i]) {
            if (m->vcoh[i]) {
                out = m->vccl[i] ? (u16)(-b.u[i]) : a.u[i];
            } else {
                u16 sum = (u16)(a.u[i] + b.u[i]);
                int carry = ((u32)a.u[i] + (u32)b.u[i]) > 0xffffu;
                int cond;
                if (m->vce[i])
                    cond = (!sum || !carry);
                else
                    cond = (!sum && !carry);
                m->vccl[i] = (u8)cond;
                out = cond ? (u16)(-b.u[i]) : a.u[i];
            }
        } else {
            if (m->vcoh[i]) {
                out = m->vcch[i] ? b.u[i] : a.u[i];
            } else {
                int cond = ((s32)a.u[i] - (s32)b.u[i]) >= 0;
                m->vcch[i] = (u8)cond;
                out = cond ? b.u[i] : a.u[i];
            }
        }
        m->accl[i] = out;
        r.u[i] = out;
    }
    for (i = 0; i < 8; i++) {
        m->vcol[i] = 0;
        m->vcoh[i] = 0;
        m->vce[i] = 0;
    }
    return r;
}

static V8 vmulf(PortMixer *m, V8 a, V8 b) {
    V8 r;
    int i;
    for (i = 0; i < 8; i++) {
        s64 prod = (s64)(s16)a.u[i] * (s64)(s16)b.u[i] * 2 + 0x8000;
        acc_set(m, i, (u64)prod);
        r.u[i] = acc_saturate(m, i, 1, 0x8000, 0x7fff);
    }
    return r;
}

static V8 vmacf(PortMixer *m, V8 a, V8 b) {
    V8 r;
    int i;
    for (i = 0; i < 8; i++) {
        s64 prod = (s64)(s16)a.u[i] * (s64)(s16)b.u[i] * 2;
        acc_add(m, i, prod);
        r.u[i] = acc_saturate(m, i, 1, 0x8000, 0x7fff);
    }
    return r;
}

static V8 vmudh(PortMixer *m, V8 a, V8 b) {
    V8 r;
    int i;
    for (i = 0; i < 8; i++) {
        s64 prod = (s64)(s16)a.u[i] * (s64)(s16)b.u[i];
        acc_set(m, i, (u64)(prod << 16));
        r.u[i] = acc_saturate(m, i, 1, 0x8000, 0x7fff);
    }
    return r;
}

static V8 vmadh(PortMixer *m, V8 a, V8 b) {
    V8 r;
    int i;
    for (i = 0; i < 8; i++) {
        s64 prod = (s64)(s16)a.u[i] * (s64)(s16)b.u[i];
        s32 result = (s32)((acc_get(m, i) >> 16) + (u64)prod);
        m->acch[i] = (u16)(result >> 16);
        m->accm[i] = (u16)result;
        r.u[i] = acc_saturate(m, i, 1, 0x8000, 0x7fff);
    }
    return r;
}

static V8 vmudm(PortMixer *m, V8 a, V8 b) {
    V8 r;
    int i;
    for (i = 0; i < 8; i++) {
        s32 prod = (s32)((s32)(s16)a.u[i] * (s32)b.u[i]);
        acc_set(m, i, (u64)(s64)prod);
        r.u[i] = m->accm[i];
    }
    return r;
}

static V8 vmadm(PortMixer *m, V8 a, V8 b) {
    V8 r;
    int i;
    for (i = 0; i < 8; i++) {
        s64 prod = (s64)(s16)a.u[i] * (s64)b.u[i];
        acc_add(m, i, prod);
        r.u[i] = acc_saturate(m, i, 1, 0x8000, 0x7fff);
    }
    return r;
}

static V8 vmudn(PortMixer *m, V8 a, V8 b) {
    V8 r;
    int i;
    for (i = 0; i < 8; i++) {
        s64 prod = (s64)(u32)a.u[i] * (s64)(s16)b.u[i];
        acc_set(m, i, (u64)(s64)(s32)prod);
        r.u[i] = m->accl[i];
    }
    return r;
}

static V8 vmadn(PortMixer *m, V8 a, V8 b) {
    V8 r;
    int i;
    for (i = 0; i < 8; i++) {
        s64 prod = (s64)(u32)a.u[i] * (s64)(s16)b.u[i];
        acc_add(m, i, prod);
        r.u[i] = acc_saturate(m, i, 0, 0x0000, 0xffff);
    }
    return r;
}

static V8 vmudl(PortMixer *m, V8 a, V8 b) {
    V8 r;
    int i;
    for (i = 0; i < 8; i++) {
        u32 prod = (u32)a.u[i] * (u32)b.u[i];
        acc_set(m, i, (u64)(u16)(prod >> 16));
        r.u[i] = m->accl[i];
    }
    return r;
}

static V8 vmadl(PortMixer *m, V8 a, V8 b) {
    V8 r;
    int i;
    for (i = 0; i < 8; i++) {
        u32 prod = (u32)a.u[i] * (u32)b.u[i];
        acc_add(m, i, (s64)(u16)(prod >> 16));
        r.u[i] = acc_saturate(m, i, 0, 0x0000, 0xffff);
    }
    return r;
}

static V8 vsar(const PortMixer *m, int which) {
    V8 r;
    int i;
    for (i = 0; i < 8; i++) {
        if (which == 0) r.u[i] = m->acch[i];
        else if (which == 1) r.u[i] = m->accm[i];
        else if (which == 2) r.u[i] = m->accl[i];
        else r.u[i] = 0;
    }
    return r;
}

/* ---- DMEM vector loads/stores ----------------------------------------- */

static V8 lqv(PortMixer *m, int addr) {
    V8 r;
    int i;
    for (i = 0; i < 8; i++) r.u[i] = rd16(m, addr + 2 * i);
    return r;
}

static void sqv(PortMixer *m, V8 v, int addr) {
    int i;
    for (i = 0; i < 8; i++) wr16(m, addr + 2 * i, v.u[i]);
}

static void ldv_into(PortMixer *m, V8 *v, int raw_e, int addr) {
    int start = (raw_e & 15) / 2;
    int count = 4;
    int i;
    if (start + count > 8) count = 8 - start;
    for (i = 0; i < count; i++) v->u[start + i] = rd16(m, addr + 2 * i);
}

static void sdv(PortMixer *m, V8 v, int raw_e, int addr) {
    int start = (raw_e & 15) / 2;
    int i;
    for (i = 0; i < 4; i++) wr16(m, addr + 2 * i, v.u[(start + i) & 7]);
}

static void lsv_into(PortMixer *m, V8 *v, int raw_e, int addr) {
    int e = raw_e & 15;
    if ((e & 1) == 0) {
        v->u[(e / 2) & 7] = rd16(m, addr);
    } else {
        /* Unaligned 2-byte vector element: transfer big-endian vector bytes. */
        int l0 = e / 2, l1 = (l0 + 1) & 7;
        u16 a = v->u[l0], b = v->u[l1];
        v->u[l0] = (u16)((a & 0xff00) | (rd16(m, addr) >> 8));
        v->u[l1] = (u16)((b & 0x00ff) | ((rd16(m, addr) & 0xff) << 8));
    }
}

static void ssv(PortMixer *m, V8 v, int raw_e, int addr) {
    int e = raw_e & 15;
    if ((e & 1) == 0) {
        wr16(m, addr, v.u[(e / 2) & 7]);
    } else {
        int l0 = e / 2, l1 = (l0 + 1) & 7;
        wr16(m, addr, (u16)((v.u[l0] & 0xff) | (v.u[l1] & 0xff00)));
    }
}

static void slv(PortMixer *m, V8 v, int raw_e, int addr) {
    int l = ((raw_e & 15) / 2) & 7;
    wr16(m, addr, v.u[l]);
    wr16(m, addr + 2, v.u[(l + 1) & 7]);
}

static void lrv_into(PortMixer *m, V8 *v, int addr) {
    int r = addr & 15;
    int nlanes = r / 2;
    int base = addr & ~15;
    int start = 8 - nlanes;
    int j;
    if ((r & 1) != 0 || nlanes <= 0) return;
    for (j = 0; j < nlanes; j++) v->u[start + j] = rd16(m, base + 2 * j);
}

static s16 mfc2(V8 v, int raw_e) {
    return (s16)v.u[((raw_e & 15) / 2) & 7];
}

static void mtc2(V8 *v, int raw_e, u16 val) {
    v->u[((raw_e & 15) / 2) & 7] = val;
}

/* ---- constants (aspMain ucode_data, DMEM 0x000..0x0BF) ---------------- */

static void init_constants(PortMixer *m) {
    static const u16 base0[8] = {
        0x0000, 0x0001, 0x0002, 0xffff, 0x0020, 0x0800, 0x7fff, 0x4000
    };
    static const u16 masks[8] = {
        0xf000, 0x0f00, 0x00f0, 0x000f, 0x0001, 0x0010, 0x0100, 0x1000
    };
    static const u16 res_const[8] = {
        0x0002, 0x0004, 0x0006, 0x0008, 0x000a, 0x000c, 0x000e, 0x0010
    };
    static const u16 res_misc[8] = {
        0x0000, 0x0001, 0x0002, 0x0004, 0x0008, 0x0010, 0x0100, 0x0200
    };
    static const u16 env_a[8] = { 1, 0, 0, 0, 1, 0, 0, 0 };
    static const u16 env_b[8] = { 0, 1, 0, 0, 0, 1, 0, 0 };
    static const u16 env_c[8] = { 0, 0, 1, 0, 0, 0, 1, 0 };
    static const u16 env_d[8] = { 0, 0, 0, 1, 0, 0, 0, 1 };
    static const u16 env_weights[8] = {
        0x2000, 0x4000, 0x6000, 0x8000, 0xa000, 0xc000, 0xe000, 0xffff
    };
    /* aspMain's resampler coefficient/interpolation table (DMEM 0x0C0..0x2BF),
     * stored as 128 big-endian 32-bit words in the microcode data image. */
    static const u32 res_table[128] = {
        0x0C3966AD, 0x0D46FFDF, 0x0B396696, 0x0E5FFFD8,
        0x0A446669, 0x0F83FFD0, 0x095A6626, 0x10B4FFC8,
        0x087D65CD, 0x11F0FFBF, 0x07AB655E, 0x1338FFB6,
        0x06E464D9, 0x148CFFAC, 0x0628643F, 0x15EBFFA1,
        0x0577638F, 0x1756FF96, 0x04D162CB, 0x18CBFF8A,
        0x043561F3, 0x1A4CFF7E, 0x03A46106, 0x1BD7FF71,
        0x031C6007, 0x1D6CFF64, 0x029F5EF5, 0x1F0BFF56,
        0x022A5DD0, 0x20B3FF48, 0x01BE5C9A, 0x2264FF3A,
        0x015B5B53, 0x241EFF2C, 0x010159FC, 0x25E0FF1E,
        0x00AE5896, 0x27A9FF10, 0x00635720, 0x297AFF02,
        0x001F559D, 0x2B50FEF4, 0xFFE2540D, 0x2D2CFEE8,
        0xFFAC5270, 0x2F0DFEDB, 0xFF7C50C7, 0x30F3FED0,
        0xFF534F14, 0x32DCFEC6, 0xFF2E4D57, 0x34C8FEBD,
        0xFF0F4B91, 0x36B6FEB6, 0xFEF549C2, 0x38A5FEB0,
        0xFEDF47ED, 0x3A95FEAC, 0xFECE4611, 0x3C85FEAB,
        0xFEC04430, 0x3E74FEAC, 0xFEB6424A, 0x4060FEAF,
        0xFEAF4060, 0x424AFEB6, 0xFEAC3E74, 0x4430FEC0,
        0xFEAB3C85, 0x4611FECE, 0xFEAC3A95, 0x47EDFEDF,
        0xFEB038A5, 0x49C2FEF5, 0xFEB636B6, 0x4B91FF0F,
        0xFEBD34C8, 0x4D57FF2E, 0xFEC632DC, 0x4F14FF53,
        0xFED030F3, 0x50C7FF7C, 0xFEDB2F0D, 0x5270FFAC,
        0xFEE82D2C, 0x540DFFE2, 0xFEF42B50, 0x559D001F,
        0xFF02297A, 0x57200063, 0xFF1027A9, 0x589600AE,
        0xFF1E25E0, 0x59FC0101, 0xFF2C241E, 0x5B53015B,
        0xFF3A2264, 0x5C9A01BE, 0xFF4820B3, 0x5DD0022A,
        0xFF561F0B, 0x5EF5029F, 0xFF641D6C, 0x6007031C,
        0xFF711BD7, 0x610603A4, 0xFF7E1A4C, 0x61F30435,
        0xFF8A18CB, 0x62CB04D1, 0xFF961756, 0x638F0577,
        0xFFA115EB, 0x643F0628, 0xFFAC148C, 0x64D906E4,
        0xFFB61338, 0x655E07AB, 0xFFBF11F0, 0x65CD087D,
        0xFFC810B4, 0x6626095A, 0xFFD00F83, 0x66690A44,
        0xFFD80E5F, 0x66960B39, 0xFFDF0D46, 0x66AD0C39
    };
    int i;
    for (i = 0; i < 8; i++) {
        wr16(m, 0x000 + 2 * i, base0[i]);
        wr16(m, 0x030 + 2 * i, masks[i]);
        wr16(m, 0x040 + 2 * i, res_const[i]);
        wr16(m, 0x050 + 2 * i, 1);
        wr16(m, 0x060 + 2 * i, res_misc[i]);
        wr16(m, 0x070 + 2 * i, env_a[i]);
        wr16(m, 0x080 + 2 * i, env_b[i]);
        wr16(m, 0x090 + 2 * i, env_c[i]);
        wr16(m, 0x0a0 + 2 * i, env_d[i]);
        wr16(m, 0x0b0 + 2 * i, env_weights[i]);
    }
    for (i = 0; i < 128; i++) {
        wr16(m, 0x0c0 + 4 * i, (u16)(res_table[i] >> 16));
        wr16(m, 0x0c0 + 4 * i + 2, (u16)(res_table[i] & 0xFFFF));
    }
}

/* ---- command implementations ------------------------------------------ */

static void cmd_setbuffer(PortMixer *m, Acmd a) {
    int flags = (int)((a.w0 >> 16) & 0xFF);
    int in = (int)(a.w0 & 0xFFFF);
    int out = (int)((a.w1 >> 16) & 0xFFFF);
    int c = (int)(a.w1 & 0xFFFF);
    if (flags & 0x8) {
        wr16(m, 0x360 + 0x0a, (u16)(in + 0x5C0));
        wr16(m, 0x360 + 0x0c, (u16)(out + 0x5C0));
        wr16(m, 0x360 + 0x0e, (u16)(c + 0x5C0));
    } else {
        wr16(m, 0x360 + 0x00, (u16)(in + 0x5C0));
        wr16(m, 0x360 + 0x02, (u16)(out + 0x5C0));
        wr16(m, 0x360 + 0x04, (u16)c);
    }
}

static void cmd_setvol(PortMixer *m, Acmd a) {
    int flags = (int)((a.w0 >> 16) & 0xFF);
    u16 v = (u16)(a.w0 & 0xFFFF);
    u16 w1 = (u16)(a.w1 & 0xFFFF);
    u16 t = (u16)((a.w1 >> 16) & 0xFFFF);
    if (flags & 0x8) {
        wr16(m, 0x360 + 0x1c, v);
        wr16(m, 0x360 + 0x1e, w1);
    } else if (flags & 0x4) {
        if (flags & 0x2) wr16(m, 0x360 + 0x06, v);
        else wr16(m, 0x360 + 0x08, v);
    } else {
        if (flags & 0x2) {
            wr16(m, 0x360 + 0x10, v);
            wr16(m, 0x360 + 0x12, t);
            wr16(m, 0x360 + 0x14, w1);
        } else {
            wr16(m, 0x360 + 0x16, v);
            wr16(m, 0x360 + 0x18, t);
            wr16(m, 0x360 + 0x1a, w1);
        }
    }
}

static void cmd_clearbuff(PortMixer *m, Acmd a) {
    int addr = (int)(a.w0 & 0xFFFF) + 0x5C0;
    int count = (int)(a.w1 & 0xFFFF);
    int rem;
    if (count == 0) return;
    for (rem = count; rem > 0; rem -= 16) {
        int i;
        for (i = 0; i < 16; i++) m->dmem[(addr + i) & 0xFFF] = 0;
        addr += 16;
    }
}

static void cmd_loadbuff(PortMixer *m, Acmd a) {
    int addr = (int)rd16(m, 0x360);
    int count = (int)rd16(m, 0x364);
    const void *src = (const void *)a.ptr;
    if (count == 0 || src == NULL) return;
    memcpy(m->dmem + addr, src, (size_t)count);
}

static void cmd_savebuff(PortMixer *m, Acmd a) {
    int addr = (int)rd16(m, 0x362);
    int count = (int)rd16(m, 0x364);
    void *dst = (void *)a.ptr;
    if (count == 0 || dst == NULL) return;
    memcpy(dst, m->dmem + addr, (size_t)count);
}

static void cmd_loadadpcm(PortMixer *m, Acmd a) {
    int count = (int)(a.w0 & 0xFFFF);
    const void *src = (const void *)a.ptr;
    if (count <= 0 || src == NULL) return;
    if (count > 0x100) count = 0x100;
    memcpy(m->dmem + 0x4C0, src, (size_t)count);
}

static void cmd_interleave(PortMixer *m, Acmd a) {
    int count = (int)rd16(m, 0x364);
    int dest = (int)rd16(m, 0x362);
    int left, right, rem;
    if (count == 0) return;
    right = (int)(a.w1 & 0xFFFF) + 0x5C0;
    left = (int)((a.w1 >> 16) & 0xFFFF) + 0x5C0;
    rem = count;
    while (rem > 0) {
        int i;
        for (i = 0; i < 8; i++) {
            wr16(m, dest + 4 * i + 0, rd16(m, left + 2 * i));
            wr16(m, dest + 4 * i + 2, rd16(m, right + 2 * i));
        }
        left += 16;
        right += 16;
        dest += 32;
        rem -= 16;
    }
}

static void cmd_demmove(PortMixer *m, Acmd a) {
    int count = (int)(a.w1 & 0xFFFF);
    int src, dst, rem;
    if (count == 0) return;
    src = (int)(a.w0 & 0xFFFF) + 0x5C0;
    dst = (int)((a.w1 >> 16) & 0xFFFF) + 0x5C0;
    rem = count;
    while (rem > 0) {
        u8 tmp[16];
        int i;
        for (i = 0; i < 16; i++) tmp[i] = m->dmem[(src + i) & 0xFFF];
        for (i = 0; i < 16; i++) m->dmem[(dst + i) & 0xFFF] = tmp[i];
        src += 16;
        dst += 16;
        rem -= 16;
    }
}

static void cmd_mixer(PortMixer *m, Acmd a) {
    int count = (int)rd16(m, 0x364);
    int dest, src, rem;
    s16 gain;
    if (count == 0) return;
    dest = (int)(a.w1 & 0xFFFF) + 0x5C0;
    src = (int)((a.w1 >> 16) & 0xFFFF) + 0x5C0;
    gain = (s16)(a.w0 & 0xFFFF);
    rem = count;
    while (rem > 0) {
        int i;
        for (i = 0; i < 16; i++) {
            s16 d = (s16)rd16(m, dest + 2 * i);
            s16 s = (s16)rd16(m, src + 2 * i);
            s64 acc = (s64)d * 32767 * 2 + 0x8000;
            acc += (s64)s * gain * 2;
            wr16(m, dest + 2 * i, (u16)clamp_s16((s32)(acc >> 16)));
        }
        rem -= 32;
        dest += 32;
        src += 32;
    }
}

static void cmd_adpcm(PortMixer *m, Acmd a) {
    int flags = (int)((a.w0 >> 16) & 0xFF);
    int in_addr = (int)rd16(m, 0x360);
    int out_addr = (int)rd16(m, 0x362);
    int count = (int)rd16(m, 0x364);
    int nframes, f, i;
    s16 prev[16];
    void *state_ptr = (void *)a.ptr;

    memset(m->dmem + out_addr, 0, 32);
    if (!(flags & 1)) {
        const void *src = (flags & 2) ? (const void *)m->loop_ptr : state_ptr;
        if (src != NULL) memcpy(m->dmem + out_addr, src, 32);
    }
    for (i = 0; i < 16; i++) prev[i] = (s16)rd16(m, out_addr + 2 * i);

    nframes = (count > 0) ? (count + 31) / 32 : 0;
    for (f = 0; f < nframes; f++) {
        u8 frame[9];
        u8 header;
        int pred, scale, sh;
        s16 book[16];
        s32 row[8][10];
        s32 ix[16];
        int j, k;

        for (i = 0; i < 9; i++)
            frame[i] = m->dmem[(in_addr + f * 9 + i) & 0xFFF];
        header = frame[0];
        pred = header & 0xF;
        scale = header >> 4;
        sh = scale < 12 ? scale : 12;
        for (i = 0; i < 16; i++)
            book[i] = (s16)rd16(m, 0x4C0 + pred * 32 + 2 * i);
        memset(row, 0, sizeof(row));
        for (k = 0; k < 8; k++) {
            row[k][0] = book[0 * 8 + k];
            row[k][1] = book[1 * 8 + k];
        }
        for (k = 1; k < 8; k++) row[k][2] = row[k - 1][1];
        row[0][2] = 1 << 11;
        for (k = 1; k < 8; k++) {
            for (j = 0; j < 8; j++)
                row[j][k + 2] = (j < k) ? 0 : row[j - k][2];
        }
        for (i = 0; i < 8; i++) {
            int hi = (frame[1 + i] >> 4) & 0xF;
            int lo = frame[1 + i] & 0xF;
            if (hi > 7) hi -= 16;
            if (lo > 7) lo -= 16;
            ix[2 * i] = (s32)hi << sh;
            ix[2 * i + 1] = (s32)lo << sh;
        }
        for (j = 0; j < 2; j++) {
            s32 vec[10];
            if (j == 0) {
                vec[0] = prev[14];
                vec[1] = prev[15];
            } else {
                vec[0] = prev[6];
                vec[1] = prev[7];
            }
            for (k = 0; k < 8; k++) vec[2 + k] = ix[8 * j + k];
            for (i = 0; i < 8; i++) {
                u32 sum = 0;
                s32 s;
                s16 out;
                for (k = 0; k < 10; k++) {
                    s32 prod = row[i][k] * vec[k];
                    sum += (u32)prod;
                }
                s = (s32)sum;
                out = clamp_s16(s >> 11);
                prev[8 * j + i] = out;
                wr16(m, out_addr + 0x20 + f * 32 + (8 * j + i) * 2, (u16)out);
            }
        }
    }
    if (state_ptr != NULL) {
        if (nframes > 0)
            memcpy(state_ptr, m->dmem + out_addr + 0x20 + (nframes - 1) * 32, 32);
        else
            memcpy(state_ptr, m->dmem + out_addr, 32);
    }
}

static void cmd_polef(PortMixer *m, Acmd a) {
    int flags = (int)((a.w0 >> 16) & 0xFF);
    int in_addr = (int)rd16(m, 0x360);
    int out_addr = (int)rd16(m, 0x362);
    int count = (int)rd16(m, 0x364);
    u16 gain = (u16)(a.w0 & 0xFFFF);
    V8 v31, v14, v16, v24, v25, v23, v22, v21, v20, v19, v18, v17, v28, v30, v26;
    int p21, p20, p19, p13, rem;

    if (count == 0) return;
    p21 = in_addr;
    p20 = out_addr;
    p19 = count;
    v14 = vzero();
    v16 = vzero();
    v28 = vzero();
    v17 = vzero();
    v18 = vzero();
    v19 = vzero();
    v20 = vzero();
    v21 = vzero();
    v22 = vzero();
    v23 = vzero();
    v24 = vzero();
    v25 = vzero();

    v31 = lqv(m, 0x000);
    mtc2(&v31, 10, gain);          /* raw byte offset 10 -> lane 5 */
    v14.u[0] = 4;
    mtc2(&v16, 0, (u16)(gain << 2));

    if (flags & 1) {
        memset(m->dmem + 0xF90, 0, 8);
    } else if (a.ptr != 0) {
        memcpy(m->dmem + 0xF90, (const void *)a.ptr, 8);
    } else {
        memset(m->dmem + 0xF90, 0, 8);
    }

    v24 = lqv(m, 0x4D0);
    v16 = vmudm(m, v24, S(v16, 0));
    ldv_into(m, &v28, 8, 0xF90);
    sqv(m, v16, 0x4D0);
    v25 = lqv(m, 0x4C0);
    p13 = 0x4C0;
    p13 -= 2; lrv_into(m, &v23, p13 + 0x20);
    p13 -= 2; lrv_into(m, &v22, p13 + 0x20);
    p13 -= 2; lrv_into(m, &v21, p13 + 0x20);
    p13 -= 2; lrv_into(m, &v20, p13 + 0x20);
    p13 -= 2; lrv_into(m, &v19, p13 + 0x20);
    p13 -= 2; lrv_into(m, &v18, p13 + 0x20);
    p13 -= 2; lrv_into(m, &v17, p13 + 0x20);

    ldv_into(m, &v30, 0, p21);
    ldv_into(m, &v30, 8, p21 + 8);
    rem = p19;
    while (rem > 0) {
        v16 = vmudh(m, v25, S(v28, 6));
        p21 += 0x10;
        v16 = vmadh(m, v24, S(v28, 7));
        rem -= 0x10;
        v16 = vmadh(m, v23, S(v30, 0));
        v16 = vmadh(m, v22, S(v30, 1));
        v16 = vmadh(m, v21, S(v30, 2));
        v16 = vmadh(m, v20, S(v30, 3));
        v28 = vmadh(m, v19, S(v30, 4));
        v16 = vmadh(m, v18, S(v30, 5));
        v16 = vmadh(m, v17, S(v30, 6));
        v16 = vmadh(m, v30, S(v31, 5));
        ldv_into(m, &v30, 0, p21);
        v26 = vsar(m, 1);
        ldv_into(m, &v30, 8, p21 + 8);
        v28 = vsar(m, 0);
        v16 = vmudn(m, v26, S(v14, 0));
        v28 = vmadh(m, v28, S(v14, 0));
        sdv(m, v28, 0, p20);
        sdv(m, v28, 8, p20 + 8);
        p20 += 0x10;
        if (rem <= 0) break;
    }
    if (a.ptr != 0) memcpy((void *)a.ptr, m->dmem + (p20 - 8), 8);
}

static void cmd_resample(PortMixer *m, Acmd a) {
    int flags = (int)((a.w0 >> 16) & 0xFF);
    int ratio = (int)(a.w0 & 0xFFFF);
    int in_addr = (int)rd_s16(m, 0x360);
    int out_addr = (int)rd_s16(m, 0x362);
    int count = (int)rd_s16(m, 0x364);
    int p8 = in_addr;
    int p19 = out_addr;
    int p18 = count;
    int p21, p20, p17, p9, p13, p5, p16, p12, p4, p15, p7, p11, p3, p14, p6, p10, p2;
    V8 v31, v25, v30, v29, v28, v27, v26, v24, v23, v22, v21, v20, v19, v18, v17, v16, v15, v14, v13, v12, v11, v10, v9, v8, v7, v6, v5, v4, v3;

    if (!(flags & 1)) {
        if (a.ptr != 0) memcpy(m->dmem + 0xF90, (const void *)a.ptr, 32);
    } else {
        memset(m->dmem + 0xF90, 0, 10);
    }
    /* state fields at +0x0A (alignment count) used only if flags bit 1. */
    if (flags & 2) {
        int v11 = (int)rd_s16(m, 0xF90 + 0x0A);
        V8 tmp = lqv(m, 0xF90 + 0x10);
        sdv(m, tmp, 0, p8 - 0x10);
        sdv(m, tmp, 8, p8 - 0x8);
        p8 -= v11;
    }
    p8 -= 8;
    v23 = vzero();
    lsv_into(m, &v23, 14, 0xF90 + 8);  /* lane7 <- state[4] */
    v16 = vzero();
    ldv_into(m, &v16, 0, 0xF90);
    sdv(m, v16, 0, p8);
    v18 = vzero();
    mtc2(&v18, 4, (u16)p8);           /* lane2 */
    mtc2(&v18, 6, 0x00c0);            /* lane3 */
    mtc2(&v18, 8, (u16)ratio);        /* lane4 */
    mtc2(&v18, 10, 0x0040);           /* lane5 */

    {
        int base = 0x40;
        v31 = lqv(m, base + 0x10);
        v25 = lqv(m, base + 0x00);
        v25 = vsub(m, v25, v31);
        v30 = lqv(m, base + 0x20);
        v29 = lqv(m, base + 0x30);
        v28 = lqv(m, base + 0x40);
        v27 = lqv(m, base + 0x50);
        v26 = lqv(m, base + 0x60);
        v25 = vsub(m, v25, v31);
        v24 = lqv(m, base + 0x70);
    }
    p21 = 0xF90 + 0x20;
    p20 = 0xF90 + 0x30;
    v22 = vzero();

    v23 = vmudm(m, v31, S(v23, 7));
    v22 = vmadm(m,  v25,  S(v18, 4));
    v23 = vmadn(m,  v31,  S(v30, 0));
    v21 = vmudn(m, v31, S(v18, 2));
    v21 = vmadn(m,  v22,  S(v30, 2));
    v17 = vmudl(m, v23, S(v18, 5));
    v17 = vmudn(m, v17, S(v30, 4));
    v17 = vmadn(m,  v31,  S(v18, 3));
    v25 = lqv(m, 0x40);
    sqv(m, v21, p21);
    sqv(m, v17, p20);
    ssv(m, v23, 7, 0xF90 + 8);        /* dead pre-loop store, mirrored */
    p17 = (int)rd_s16(m, p21 + 0x0);
    p9  = (int)rd_s16(m, p20 + 0x0);
    p13 = (int)rd_s16(m, p21 + 0x8);
    p5  = (int)rd_s16(m, p20 + 0x8);
    p16 = (int)rd_s16(m, p21 + 0x2);
    p8  = (int)rd_s16(m, p20 + 0x2);
    p12 = (int)rd_s16(m, p21 + 0xA);
    p4  = (int)rd_s16(m, p20 + 0xA);
    p15 = (int)rd_s16(m, p21 + 0x4);
    p7  = (int)rd_s16(m, p20 + 0x4);
    p11 = (int)rd_s16(m, p21 + 0xC);
    p3  = (int)rd_s16(m, p20 + 0xC);
    p14 = (int)rd_s16(m, p21 + 0x6);
    p6  = (int)rd_s16(m, p20 + 0x6);
    p10 = (int)rd_s16(m, p21 + 0xE);
    p2  = (int)rd_s16(m, p20 + 0xE);

    v16 = vzero(); v15 = vzero(); v14 = vzero(); v13 = vzero();
    v12 = vzero(); v11 = vzero(); v10 = vzero(); v9 = vzero();

    for (;;) {
        ldv_into(m, &v16, 0, p17);
        v23 = vmudm(m, v31, S(v23, 7));
        ldv_into(m, &v15, 0, p9);
        v23 = vmadh(m,  v31,  S(v22, 7));
        ldv_into(m, &v16, 8, p13);
        v22 = vmadm(m,  v25,  S(v18, 4));
        ldv_into(m, &v15, 8, p5);
        v23 = vmadn(m,  v31,  S(v30, 0));
        ldv_into(m, &v14, 0, p16);
        v21 = vmudn(m, v31, S(v18, 2));
        ldv_into(m, &v13, 0, p8);
        v21 = vmadn(m,  v22,  S(v30, 2));
        ldv_into(m, &v14, 8, p12);
        v17 = vmudl(m, v23, S(v18, 5));
        ldv_into(m, &v13, 8, p4);
        ldv_into(m, &v12, 0, p15);
        ldv_into(m, &v11, 0, p7);
        ldv_into(m, &v12, 8, p11);
        v17 = vmudn(m, v17, S(v30, 4));
        ldv_into(m, &v11, 8, p3);
        ldv_into(m, &v10, 0, p14);
        ldv_into(m, &v9, 0, p6);
        v17 = vmadn(m,  v31,  S(v18, 3));
        ldv_into(m, &v10, 8, p10);
        v8 = vmulf(m, v16, v15);
        ldv_into(m, &v9, 8, p2);
        v7 = vmulf(m, v14, v13);
        sqv(m, v21, p21);
        v6 = vmulf(m, v12, v11);
        sqv(m, v17, p20);
        p17 = (int)rd_s16(m, p21 + 0x0);
        v5 = vmulf(m, v10, v9);
        p9  = (int)rd_s16(m, p20 + 0x0);
        v8 = vadd(m, v8, Q(v8, 1));
        p13 = (int)rd_s16(m, p21 + 0x8);
        v7 = vadd(m, v7, Q(v7, 1));
        p5  = (int)rd_s16(m, p20 + 0x8);
        v6 = vadd(m, v6, Q(v6, 1));
        p16 = (int)rd_s16(m, p21 + 0x2);
        v5 = vadd(m, v5, Q(v5, 1));
        p8  = (int)rd_s16(m, p20 + 0x2);
        v8 = vadd(m, v8, H(v8, 2));
        p12 = (int)rd_s16(m, p21 + 0xA);
        v7 = vadd(m, v7, H(v7, 2));
        p4  = (int)rd_s16(m, p20 + 0xA);
        v6 = vadd(m, v6, H(v6, 2));
        p15 = (int)rd_s16(m, p21 + 0x4);
        v5 = vadd(m, v5, H(v5, 2));
        p7  = (int)rd_s16(m, p20 + 0x4);
        v4 = vmudn(m, v29, H(v8, 0));
        p11 = (int)rd_s16(m, p21 + 0xC);
        v4 = vmadn(m,  v28,  H(v7, 0));
        p3  = (int)rd_s16(m, p20 + 0xC);
        v4 = vmadn(m,  v27,  H(v6, 0));
        p14 = (int)rd_s16(m, p21 + 0x6);
        v4 = vmadn(m,  v26,  H(v5, 0));
        p6  = (int)rd_s16(m, p20 + 0x6);
        p10 = (int)rd_s16(m, p21 + 0xE);
        p18 -= 0x10;
        sqv(m, v4, p19);
        if (p18 <= 0) {
            p2 = (int)rd_s16(m, p20 + 0xE);
            break;
        }
        p2 = (int)rd_s16(m, p20 + 0xE);
        p19 += 0x10;
    }

    ssv(m, v23, 0, 0xF90 + 8);
    v16 = vzero();
    ldv_into(m, &v16, 0, p17);
    sdv(m, v16, 0, 0xF90 + 0);
    {
        int orig_in = (int)rd_s16(m, 0x360);
        int diff, rem;
        p17 += 8;
        diff = p17 - orig_in;
        rem = diff & 0xF;
        p17 -= rem;
        if (rem != 0) rem = 16 - rem;
        wr16(m, 0xF90 + 0x0A, (u16)rem);
        v3 = lqv(m, p17);
        sqv(m, v3, 0xF90 + 0x10);
    }
    if (a.ptr != 0) memcpy((void *)a.ptr, m->dmem + 0xF90, 32);
}

static void cmd_envmixer_real(PortMixer *m, Acmd a);

/* ---- dispatcher -------------------------------------------------------- */

PortMixer *portMixerCreate(void) {
    PortMixer *m = (PortMixer *)calloc(1, sizeof(PortMixer));
    if (m != NULL) portMixerReset(m);
    return m;
}

void portMixerDestroy(PortMixer *m) {
    free(m);
}

void portMixerReset(PortMixer *m) {
    if (m == NULL) return;
    memset(m, 0, sizeof(*m));
    init_constants(m);
}

void portMixerExecute(PortMixer *m, const Acmd *list, int count) {
    int i;
    if (m == NULL || list == NULL) return;
    for (i = 0; i < count; i++) {
        const Acmd *a = &list[i];
        int op = (int)(a->w0 >> 24);
        switch (op) {
        case A_CLEARBUFF: cmd_clearbuff(m, *a); break;
        case A_LOADBUFF: cmd_loadbuff(m, *a); break;
        case A_SAVEBUFF: cmd_savebuff(m, *a); break;
        case A_SETBUFF: cmd_setbuffer(m, *a); break;
        case A_SETVOL: cmd_setvol(m, *a); break;
        case A_DMEMMOVE: cmd_demmove(m, *a); break;
        case A_LOADADPCM: cmd_loadadpcm(m, *a); break;
        case A_INTERLEAVE: cmd_interleave(m, *a); break;
        case A_MIXER: cmd_mixer(m, *a); break;
        case A_POLEF: cmd_polef(m, *a); break;
        case A_RESAMPLE: cmd_resample(m, *a); break;
        case A_ADPCM: cmd_adpcm(m, *a); break;
        case A_ENVMIXER: cmd_envmixer_real(m, *a); break;
        case A_SETLOOP: m->loop_ptr = a->ptr; break;
        case A_SEGMENT:
        case 0:
        default:
            break;
        }
    }
}

/* ---- exact envelope mixer transcription ------------------------------- */

static void cmd_envmixer_real(PortMixer *m, Acmd a) {
    int flags = (int)((a.w0 >> 16) & 0xFF);
    int init = flags & 1;
    int aux = flags & 8;
    int p13, p19, p18, p17, p16, p14, stride;
    int g21, g20;
    V8 v0, v31, v10, v24, v30, v17, v29, v27, v21, v20, v23, v22, v28, v26, v18, v19, v16, v15;

    v0 = vzero();
    v31 = lqv(m, 0x50);
    v10 = lqv(m, 0x00);

    if (!init) {
        if (a.ptr != 0) memcpy(m->dmem + 0xF90, (const void *)a.ptr, 0x50);
        v20 = lqv(m, 0xF90 + 0x00);
        v21 = lqv(m, 0xF90 + 0x10);
        v18 = lqv(m, 0xF90 + 0x20);
        v19 = lqv(m, 0xF90 + 0x30);
        v24 = lqv(m, 0xF90 + 0x40);
    } else {
        v20 = vzero();
        v21 = vzero();
        v18 = vzero();
        v19 = vzero();
        v24 = lqv(m, 0x360 + 0x10);
    }

    p13 = (int)rd_s16(m, 0x360 + 0x00);
    p19 = (int)rd_s16(m, 0x360 + 0x02);
    p18 = (int)rd_s16(m, 0x360 + 0x0a);
    p17 = (int)rd_s16(m, 0x360 + 0x0c);
    p16 = (int)rd_s16(m, 0x360 + 0x0e);
    p14 = (int)rd_s16(m, 0x360 + 0x04);
    stride = 0x10;
    g21 = mfc2(v24, 2);
    g20 = mfc2(v24, 8);
    if (!aux) {
        p17 = 0xF90 + 0x50;
        p16 = p17;
        stride = 0;
    }
    v30 = vzero(); v17 = vzero(); v29 = vzero(); v27 = vzero();
    v23 = vzero(); v22 = vzero(); v28 = vzero(); v26 = vzero();
    v16 = vzero(); v15 = vzero();

    if (init) {
        v30 = lqv(m, 0xB0);
        v17 = lqv(m, p13);
        v29 = lqv(m, p19);
        v27 = lqv(m, p17);
        v21 = vzero();
        v20 = vzero();
        lsv_into(m, &v20, 14, 0x360 + 0x06);   /* lane7 <- cvolL */
        v23 = vmudm(m, v20, S(v24, 2));
        v22 = vmadh(m, v20, S(v24, 1));
        v23 = vmadn(m,  v31,  S(v0, 0));
        v23 = vsubc(m, v23, v21);
        v22 = vsub(m, v22, v20);
        v23 = vmudl(m, v30, S(v23, 7));
        v23 = vmadn(m, v30, S(v22, 7));
        v22 = vmadm(m,  v31,  S(v0, 0));
        v21 = vmadm(m,  v31,  S(v21, 7));
        v20 = vmadh(m,  v31,  S(v20, 7));
        v21 = vmadn(m,  v31,  S(v0, 0));
        if (g21 > 0) v20 = vcl(m, v20, S(v24, 0));
        else v20 = vge(m, v20, S(v24, 0));
        v16 = vmulf(m, v20, S(v24, 6));
        v15 = vmulf(m, v20, S(v24, 7));
        v29 = vmulf(m, v29, S(v10, 6));
        v29 = vmacf(m,  v17,  v16);
        v27 = vmulf(m, v27, S(v10, 6));
        v27 = vmacf(m,  v17,  v15);
        sqv(m, v29, p19);
        sqv(m, v27, p17);
        v28 = lqv(m, p18);
        v26 = lqv(m, p16);
        v19 = vzero();
        v18 = vzero();
        lsv_into(m, &v18, 14, 0x360 + 0x08);   /* lane7 <- cvolR */
        v23 = vmudm(m, v18, S(v24, 5));
        v22 = vmadh(m, v18, S(v24, 4));
        v23 = vmadn(m,  v31,  S(v0, 0));
        v23 = vsubc(m, v23, v19);
        v22 = vsub(m, v22, v18);
        v23 = vmudl(m, v30, S(v23, 7));
        v23 = vmadn(m, v30, S(v22, 7));
        v22 = vmadm(m,  v31,  S(v0, 0));
        v19 = vmadm(m,  v31,  S(v19, 7));
        v18 = vmadh(m,  v31,  S(v18, 7));
        v19 = vmadn(m,  v31,  S(v0, 0));
        if (g20 > 0) v18 = vcl(m, v18, S(v24, 3));
        else v18 = vge(m, v18, S(v24, 3));
        v16 = vmulf(m, v18, S(v24, 6));
        v15 = vmulf(m, v18, S(v24, 7));
        v28 = vmulf(m, v28, S(v10, 6));
        v28 = vmacf(m,  v17,  v16);
        v26 = vmulf(m, v26, S(v10, 6));
        v26 = vmacf(m,  v17,  v15);
        sqv(m, v28, p18);
        sqv(m, v26, p16);
        p14 -= 0x10;
        p13 += 0x10;
        p19 += 0x10;
        p18 += 0x10;
        p17 += stride;
        p16 += stride;
    }

    /* L_1CF0 */
    v23 = vmudl(m, v21, S(v24, 2));
    v23 = vmadm(m,  v20,  S(v24, 2));
    v23 = vmadn(m,  v21,  S(v24, 1));
    v20 = vmadh(m, v20, S(v24, 1));
    v21 = vmadn(m,  v31,  S(v0, 0));

    for (;;) {
        int do_jump_1d50;
        v17 = lqv(m, p13);
        do_jump_1d50 = 0;
        if (g21 > 0) {
            v20 = vcl(m, v20, S(v24, 0));
            v23 = vmudl(m, v19, S(v24, 5));
            v23 = vmadm(m,  v18,  S(v24, 5));
            v23 = vmadn(m,  v19,  S(v24, 4));
            v29 = lqv(m, p19);
            v18 = vmadh(m, v18, S(v24, 4));
            v27 = lqv(m, p17);
            v19 = vmadn(m,  v31,  S(v0, 0));
            do_jump_1d50 = 1;
        } else {
            v20 = vge(m, v20, S(v24, 0));
            v23 = vmudl(m, v19, S(v24, 5));
            v23 = vmadm(m,  v18,  S(v24, 5));
            v23 = vmadn(m,  v19,  S(v24, 4));
            v29 = lqv(m, p19);
            v18 = vmadh(m, v18, S(v24, 4));
            v27 = lqv(m, p17);
            v19 = vmadn(m,  v31,  S(v0, 0));
            do_jump_1d50 = 1;
        }
        (void)do_jump_1d50;

        v16 = vmulf(m, v20, S(v24, 6));
        sqv(m, v20, 0xF90);
        v15 = vmulf(m, v20, S(v24, 7));
        sqv(m, v21, 0xF90 + 0x10);
        v29 = vmulf(m, v29, S(v10, 6));
        v29 = vmacf(m,  v17,  v16);
        v28 = lqv(m, p18);
        v27 = vmulf(m, v27, S(v10, 6));
        v26 = lqv(m, p16);
        v27 = vmacf(m,  v17,  v15);
        sqv(m, v29, p19);
        if (g20 > 0) {
            v18 = vcl(m, v18, S(v24, 3));
            v23 = vmudl(m, v21, S(v24, 2));
            sqv(m, v27, p17);
            v23 = vmadm(m,  v20,  S(v24, 2));
            v23 = vmadn(m,  v21,  S(v24, 1));
            v20 = vmadh(m, v20, S(v24, 1));
            v21 = vmadn(m,  v31,  S(v0, 0));
        } else {
            v18 = vge(m, v18, S(v24, 3));
            v23 = vmudl(m, v21, S(v24, 2));
            sqv(m, v27, p17);
            v23 = vmadm(m,  v20,  S(v24, 2));
            v23 = vmadn(m,  v21,  S(v24, 1));
            v20 = vmadh(m, v20, S(v24, 1));
            v21 = vmadn(m,  v31,  S(v0, 0));
        }
        v16 = vmulf(m, v18, S(v24, 6));
        p14 -= 0x10;
        v15 = vmulf(m, v18, S(v24, 7));
        p19 += 0x10;
        v28 = vmulf(m, v28, S(v10, 6));
        p17 += stride;
        v28 = vmacf(m,  v17,  v16);
        p13 += 0x10;
        v26 = vmulf(m, v26, S(v10, 6));
        v26 = vmacf(m,  v17,  v15);
        sqv(m, v28, p18);
        p18 += 0x10;
        if (p14 <= 0) {
            sqv(m, v26, p16);
            break;
        }
        sqv(m, v26, p16);
        p16 += stride;
    }

    sqv(m, v18, 0xF90 + 0x20);
    sqv(m, v19, 0xF90 + 0x30);
    sqv(m, v24, 0xF90 + 0x40);
    if (a.ptr != 0) memcpy((void *)a.ptr, m->dmem + 0xF90, 0x50);
}
