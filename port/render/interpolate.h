#ifndef PORT_INTERPOLATE_H
#define PORT_INTERPOLATE_H

/* Column-major affine transforms. Returns zero and copies the new pose
 * for a discontinuity. View translations are interpolated as world eyes. */
int portInterpolatePose(float out[16], const float from[16], const float to[16],
                        float t, int view);

#endif
