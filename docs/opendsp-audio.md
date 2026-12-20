# OpenDSP audio

The game uses a single ADPCM path for all configurations. The bundled
OpenDSP library loads its embedded firmware in memory for the running
process. A separate dspfirm.cdc is unnecessary for OpenDSP.

If OpenDSP fails, the same ADPCM path can use NDSP with existing system
DSP firmware. If neither firmware initializes, the game runs muted.
Channel 0 carries the main bus for unsupported waves and overflow. If
the bank cannot be mounted, that bus keeps audio working.

See [direct audio](direct-sfx.txt) for voice timing, effects and hardware checks.
