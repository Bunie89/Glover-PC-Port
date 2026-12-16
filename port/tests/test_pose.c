#include "../render/interpolate.h"

#include <math.h>
#include <stdio.h>
#include <string.h>

#define CHECK(expr) do { if (!(expr)) { fprintf(stderr, "failed: %s\n", #expr); return 1; } } while (0)

static void rotate(float m[16], float degrees) {
    float radians = degrees * 0.01745329252f;
    m[0] = m[5] = cosf(radians);
    m[1] = sinf(radians);
    m[4] = -m[1];
}

int main(void) {
    float a[16] = {1,0,0,0, 0,1,0,0, 0,0,1,0, 0,0,0,1};
    float b[16], result[16];
    memcpy(b, a, sizeof(b));
    /* Across the angle wrap, go through 180, not through zero. */
    rotate(a, 170);
    rotate(b, -170);
    b[12] = 40;
    b[10] = 3;
    CHECK(portInterpolatePose(result, a, b, 0.5f, 0));
    CHECK(fabsf(result[0]+1) < 1e-5f && fabsf(result[1]) < 1e-5f);
    CHECK(result[12] == 20 && result[10] == 2);
    CHECK(portInterpolatePose(result, a, b, 1, 0) && !memcmp(result, b, sizeof(b)));
    /* Rotate the camera in place far from the origin. Directly lerping
     * the view translation would cause a spurious orbit. */
    rotate(a, 0);
    rotate(b, 40);
    b[10] = 1;
    a[12] = -500;
    b[12] = -500*b[0];
    b[13] = -500*b[1];
    CHECK(portInterpolatePose(result, a, b, 0.25f, 1));
    CHECK(fabsf(result[1]-sinf(0.1745329252f)) < 1e-5f);
    CHECK(fabsf(result[12]+500*result[0]) < 0.001f);
    CHECK(fabsf(result[13]+500*result[1]) < 0.001f);
    b[14] = 500;
    CHECK(!portInterpolatePose(result, a, b, 0.5f, 1) && !memcmp(result, b, sizeof(b)));
    b[10] = 0;
    CHECK(!portInterpolatePose(result, a, b, 0.5f, 0));

    /* A falling ball spins 60 degrees and flattens on impact. Its world
     * radii should blend independently of rotation, including on rebound. */
    float round[16] = {.05f,0,0,0, 0,.05f,0,0, 0,0,.05f,0, 0,30,0,1};
    float hit[16] = {0};
    rotate(hit, 60);
    hit[0] *= .075f;
    hit[4] *= .075f;
    hit[1] *= .025f;
    hit[5] *= .025f;
    hit[10] = .075f;
    hit[13] = 10;
    hit[15] = 1;
    for (int i = 0; i <= 5; i++) {
        float t = i / 5.0f, angle = t*1.04719755f;
        float xz = .05f + t*.025f, y = .05f - t*.025f;
        CHECK(portInterpolatePose(result, round, hit, t, 0));
        CHECK(fabsf(result[13] - (30-20*t)) < 1e-5f);
        CHECK(fabsf(result[0] - xz*cosf(angle)) < 1e-6f);
        CHECK(fabsf(result[4] + xz*sinf(angle)) < 1e-6f);
        CHECK(fabsf(result[1] - y*sinf(angle)) < 1e-6f);
        CHECK(fabsf(result[5] - y*cosf(angle)) < 1e-6f);
        CHECK(fabsf(result[10] - xz) < 1e-6f);
        CHECK(portInterpolatePose(b, hit, round, 1-t, 0));
        for (int j = 0; j < 16; j++) CHECK(fabsf(b[j]-result[j]) < 1e-5f);
    }
    /* An angled surface produces off-diagonal stretch even without spin. */
    float slope[16] = {.05f,.025f,0,0, .025f,.05f,0,0, 0,0,.075f,0, 0,10,0,1};
    CHECK(portInterpolatePose(result, round, slope, .5f, 0));
    CHECK(fabsf(result[1]-.0125f) < 1e-6f && fabsf(result[4]-.0125f) < 1e-6f);
    return 0;
}
