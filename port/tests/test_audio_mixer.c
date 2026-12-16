/*
 * ROM-free unit tests for the native audio command mixer.
 *
 * Synthetic cases pin the command layouts and fixed-point rounding rules:
 * ADPCM frame/state layout, resampler table/history ramp, envelope-mixer
 * constant pass-through, interleave and DMEM copy.
 */
#include "port_mixer.h"
#include "PR/abi.h"

#include <stdio.h>
#include <string.h>

static int failures;
#define CHECK(cond, msg) do { \
    if (!(cond)) { \
        fprintf(stderr, "FAIL %s:%d: %s\n", __FILE__, __LINE__, msg); \
        failures++; \
    } \
} while (0)

static void test_adpcm(void) {
    static const s16 book[16] = {0};
    static const u8 frame[9] = {
        0x00, 0x12, 0x34, 0x56, 0x78, 0x9A, 0xBC, 0xDE, 0xF0
    };
    static const s16 expect[16] = {
        1, 2, 3, 4, 5, 6, 7, -8, -7, -6, -5, -4, -3, -2, -1, 0
    };
    s16 out[16];
    s16 state[16];
    Acmd list[16];
    Acmd *p = list;
    PortMixer *mix = portMixerCreate();
    int i;

    memset(out, 0, sizeof(out));
    memset(state, 0, sizeof(state));
    aLoadADPCM(p++, (s32)sizeof(book), book);
    aSetBuffer(p++, 0, 0, 0, 64);
    aLoadBuffer(p++, frame);
    aSetLoop(p++, state);
    aSetBuffer(p++, 0, 0, 0x140, (s32)sizeof(out));
    aADPCMdec(p++, A_INIT, state);
    aSetBuffer(p++, 0, 0, 0x160, (s32)sizeof(out));
    aSaveBuffer(p++, out);
    portMixerExecute(mix, list, (int)(p - list));
    for (i = 0; i < 16; i++) {
        CHECK(out[i] == expect[i], "ADPCM decoded sample");
        CHECK(state[i] == expect[i], "ADPCM decoder history state");
    }
    portMixerDestroy(mix);
}

static void test_resample_constant(void) {
    s16 in[160];
    s16 out[160];
    s16 state[16];
    Acmd list[16];
    Acmd *p = list;
    PortMixer *mix = portMixerCreate();
    int i;

    for (i = 0; i < 160; i++) in[i] = 10000;
    memset(out, 0, sizeof(out));
    memset(state, 0, sizeof(state));
    aSetBuffer(p++, 0, 0x160, 0, 320);
    aLoadBuffer(p++, in);
    aSetBuffer(p++, 0, 0x160, 0, 320);
    aResample(p++, A_INIT, 0x8000, state);
    aSetBuffer(p++, 0, 0, 0, 320);
    aSaveBuffer(p++, out);
    portMixerExecute(mix, list, (int)(p - list));
    /* The resampler's coefficient table and history produce this short
     * startup ramp before settling on 10000 * 32768/32767 ~= 10004. */
    CHECK(out[0] == 0, "resample start");
    CHECK(out[1] == -10, "resample ramp 1");
    CHECK(out[2] == 1027, "resample ramp 2");
    CHECK(out[3] == 9049, "resample ramp 3");
    for (i = 4; i < 160; i++)
        CHECK(out[i] == 10004, "resample steady pass-through");
    portMixerDestroy(mix);
}

static void test_envmixer_constant(void) {
    s16 in[160];
    s16 outL[160], outR[160];
    s16 state[40];
    Acmd list[32];
    Acmd *p = list;
    PortMixer *mix = portMixerCreate();
    int i;

    for (i = 0; i < 160; i++) in[i] = 10000;
    memset(outL, 0, sizeof(outL));
    memset(outR, 0, sizeof(outR));
    memset(state, 0, sizeof(state));
    aSetBuffer(p++, 0, 0x160, 0, 320);
    aLoadBuffer(p++, in);
    aSetBuffer(p++, A_MAIN, 0x160, 0x440, 320);
    aSetBuffer(p++, A_AUX, 0x580, 0x6c0, 0x800);
    aSetVolume(p++, A_LEFT | A_VOL, 0x7fff, 0, 0);
    aSetVolume(p++, A_RIGHT | A_VOL, 0x7fff, 0, 0);
    aSetVolume(p++, A_LEFT | A_RATE, 0x7fff, 0x7fff, 0);
    aSetVolume(p++, A_RIGHT | A_RATE, 0x7fff, 0x7fff, 0);
    aSetVolume(p++, A_AUX, 0x7fff, 0, 0);
    aEnvMixer(p++, A_INIT | A_AUX, state);
    aSetBuffer(p++, 0, 0, 0x440, 320);
    aSaveBuffer(p++, outL);
    aSetBuffer(p++, 0, 0, 0x580, 320);
    aSaveBuffer(p++, outR);
    portMixerExecute(mix, list, (int)(p - list));
    /* Full-volume centre pan with dry amount ~32767: each sample is
     * round(10000 * 32767 / 32768) = 9999. */
    for (i = 0; i < 160; i++) {
        CHECK(outL[i] == 9999, "envmixer left pass-through");
        CHECK(outR[i] == 9999, "envmixer right pass-through");
    }
    portMixerDestroy(mix);
}

static void test_interleave_demmove(void) {
    s16 left[8] = {1, 2, 3, 4, 5, 6, 7, 8};
    s16 right[8] = {101, 102, 103, 104, 105, 106, 107, 108};
    s16 out[16];
    Acmd list[32];
    Acmd *p = list;
    PortMixer *mix = portMixerCreate();
    int i;

    memset(out, 0, sizeof(out));
    aSetBuffer(p++, 0, 0x100, 0, 16);
    aLoadBuffer(p++, left);
    aSetBuffer(p++, 0, 0x140, 0, 16);
    aLoadBuffer(p++, right);
    aSetBuffer(p++, 0, 0, 0x180, 16);
    aInterleave(p++, 0x100, 0x140);
    aDMEMMove(p++, 0x180, 0x1c0, 32);
    aSetBuffer(p++, 0, 0, 0x1c0, 32);
    aSaveBuffer(p++, out);
    portMixerExecute(mix, list, (int)(p - list));
    for (i = 0; i < 8; i++) {
        CHECK(out[2 * i] == left[i], "interleave left channel");
        CHECK(out[2 * i + 1] == right[i], "interleave right channel");
    }
    portMixerDestroy(mix);
}

int main(void) {
    test_adpcm();
    test_resample_constant();
    test_envmixer_constant();
    test_interleave_demmove();
    if (failures != 0) {
        fprintf(stderr, "audio mixer tests: %d failure(s)\n", failures);
        return 1;
    }
    printf("audio mixer tests: ok\n");
    return 0;
}
