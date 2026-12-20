/* Host-only traps. A direct sound must bypass every software audio command. */
#include <stdlib.h>
void __freeParam(void *p) { (void)p; }
void *alGlobals;
void _freePVoice(void) { abort(); }
void aEnvMixerImpl(void) { abort(); }
void aSetBufferImpl(void) { abort(); }
void aSetVolumeImpl(void) { abort(); }
void osSyncPrintf(void) { abort(); }
void osVirtualToPhysical(void) { abort(); }
