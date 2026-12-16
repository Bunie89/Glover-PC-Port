#ifndef PORT_MIXER_H
#define PORT_MIXER_H

#include "common.h"
#include "PR/abi.h"

#ifdef __cplusplus
extern "C" {
#endif

/* Native C implementation of the 16 audio microcode commands (aspMain's
 * ABI).  The command list is built by the host-compiled libaudio synthesis
 * graph; this engine executes those commands directly in fixed-point C
 * against a 4 KiB DMEM image.  It is a DSP command implementation, not an
 * RSP instruction interpreter. */
typedef struct PortMixer PortMixer;

PortMixer *portMixerCreate(void);
void portMixerDestroy(PortMixer *mixer);
void portMixerReset(PortMixer *mixer);
void portMixerExecute(PortMixer *mixer, const Acmd *list, int count);

#ifdef __cplusplus
}
#endif

#endif /* PORT_MIXER_H */
