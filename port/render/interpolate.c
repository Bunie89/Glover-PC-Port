#include "interpolate.h"

#include <math.h>
#include <string.h>

typedef struct Pose {
    float pos[3], scale[3], q[4], rotation[3][3];
    int deformed;
} Pose;

static float dot3(const float *a, const float *b) {
    return a[0]*b[0] + a[1]*b[1] + a[2]*b[2];
}

/* Polar iteration R <- (R + inverse-transpose(R))/2. The ball squashes
 * along the impact normal, independently of its spin. Normalizing each
 * column separately would lose that direction and distort the rotation. */
static int polar_rotation(float r[3][3], const float *m, float size) {
    for (int i = 0; i < 3; i++)
        for (int j = 0; j < 3; j++) r[i][j] = m[4*j+i] / size;
    for (int step = 0; step < 12; step++) {
        float cof[3][3], change = 0;
        for (int i = 0; i < 3; i++) {
            int a = (i+1)%3, b = (i+2)%3;
            for (int j = 0; j < 3; j++) {
                int c = (j+1)%3, d = (j+2)%3;
                cof[i][j] = r[a][c]*r[b][d] - r[a][d]*r[b][c];
            }
        }
        float det = dot3(r[0], cof[0]);
        if (!(fabsf(det) > 1e-8f)) return 0;
        for (int i = 0; i < 3; i++) {
            for (int j = 0; j < 3; j++) {
                float delta = 0.5f*(cof[i][j]/det - r[i][j]);
                r[i][j] += delta;
                change += delta*delta;
            }
        }
        if (change < 1e-12f) return 1;
    }
    return 0;
}

static int unpack(Pose *p, const float *m, int view) {
    float (*r)[3] = p->rotation, cross[3], *q = p->q;
    int i, j, k;
    for (i = 0; i < 3; i++) {
        const float *col = m + 4*i;
        float len = sqrtf(dot3(col, col));
        if (!(len > 1e-6f)) return 0;
        p->scale[i] = view ? 1.0f : len;
        p->pos[i] = view ? -dot3(col, m + 12) : m[12+i];
        for (j = 0; j < 3; j++) r[j][i] = col[j] / len;
    }
    for (i = 0; i < 3; i++) {
        j = (i+1)%3;
        k = (i+2)%3;
        cross[i] = r[0][j]*r[1][k] - r[0][k]*r[1][j];
    }
    float det = dot3(cross, r[2]);
    p->deformed = 0;
    if (view) {
        if (fabsf(det) < 0.999f) return 0;
    } else {
        for (i = 0; i < 3; i++) {
            j = (i+1)%3;
            if (fabsf(dot3(m+4*i, m+4*j)) > 1e-4f*p->scale[i]*p->scale[j]) {
                p->deformed = 1;
                if (!polar_rotation(r, m, sqrtf(dot3(p->scale, p->scale)))) return 0;
                break;
            }
        }
    }
    /* Keep reflections in the scale, not the rotation. */
    if (det < 0) {
        p->scale[0] = -p->scale[0];
        for (i = 0; i < 3; i++) r[i][0] = -r[i][0];
    }
    float trace = r[0][0] + r[1][1] + r[2][2];
    if (trace > 0) {
        float s = 2 * sqrtf(1 + trace);
        q[3] = s * 0.25f;
        q[0] = (r[2][1]-r[1][2])/s;
        q[1] = (r[0][2]-r[2][0])/s;
        q[2] = (r[1][0]-r[0][1])/s;
    } else {
        i = r[0][0] > r[1][1] ? 0 : 1;
        if (r[2][2] > r[i][i]) i = 2;
        j = (i+1)%3;
        k = (i+2)%3;
        float s = 2 * sqrtf(1 + r[i][i] - r[j][j] - r[k][k]);
        q[i] = s * 0.25f;
        q[j] = (r[i][j]+r[j][i])/s;
        q[k] = (r[i][k]+r[k][i])/s;
        q[3] = (r[k][j]-r[j][k])/s;
    }
    return 1;
}

/* World-space stretch S = M R^T, with any reflection factored out. */
static float stretch(const Pose *p, const float *m, int i, int j) {
    const float *r = p->rotation[j];
    float x = p->scale[0] < 0 ? -m[i] : m[i];
    return x*r[0] + m[4+i]*r[1] + m[8+i]*r[2];
}

int portInterpolatePose(float out[16], const float from[16], const float to[16],
                        float t, int view) {
    Pose a, b;
    float delta[3], pos[3], q[4];
    memcpy(out, to, 16*sizeof(float));
    if (!memcmp(from, to, 16*sizeof(float))) return 1;
    if (!unpack(&a, from, view) || !unpack(&b, to, view) ||
        a.scale[0]*b.scale[0] < 0) return 0;
    float d = dot3(a.q, b.q) + a.q[3]*b.q[3];
    for (int i = 0; i < 3; i++) delta[i] = b.pos[i] - a.pos[i];
    /* Teleports and hard camera cuts must not fly through the level. */
    if (dot3(delta, delta) > 128*128 || (view && fabsf(d) < 0.8660254f)) return 0;
    if (t >= 1) return 1;
    if (t <= 0) {
        memcpy(out, from, 16*sizeof(float));
        return 1;
    }
    /* Shortest arc, with a linear limit for coincident rotations. */
    float u = 1-t, v = t;
    if (fabsf(d) < 0.9995f) {
        float theta = acosf(fabsf(d));
        u = sinf(u*theta);
        v = sinf(v*theta);
    }
    if (d < 0) v = -v;
    for (int i = 0; i < 4; i++) q[i] = u*a.q[i] + v*b.q[i];
    float f = 2 / (dot3(q,q) + q[3]*q[3]);
    int deform = a.deformed || b.deformed;
    for (int i = 0; i < 3; i++) {
        int j = (i+1)%3, k = (i+2)%3;
        float scale = deform ? 1 : a.scale[i] + t*(b.scale[i]-a.scale[i]);
        out[4*i+i] = scale*(1-f*(q[j]*q[j]+q[k]*q[k]));
        out[4*i+j] = scale*f*(q[i]*q[j]+q[k]*q[3]);
        out[4*i+k] = scale*f*(q[i]*q[k]-q[j]*q[3]);
        pos[i] = a.pos[i] + t*delta[i];
    }
    if (deform) {
        float s[3][3];
        for (int i = 0; i < 3; i++) {
            for (int j = 0; j < 3; j++) {
                float start = stretch(&a, from, i, j);
                s[i][j] = start + t*(stretch(&b, to, i, j)-start);
            }
        }
        for (int j = 0; j < 3; j++) {
            float col[3] = {out[4*j], out[4*j+1], out[4*j+2]};
            float sign = j == 0 && a.scale[0] < 0 ? -1 : 1;
            for (int i = 0; i < 3; i++) out[4*j+i] = sign*dot3(s[i], col);
        }
    }
    for (int i = 0; i < 3; i++) {
        out[12+i] = view ? -(out[i]*pos[0]+out[4+i]*pos[1]+out[8+i]*pos[2]) : pos[i];
    }
    return 1;
}
