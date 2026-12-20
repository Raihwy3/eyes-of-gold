# Phase 3.1 hardware audio probe

Run `.venv/bin/python3 native-engine/tools/build_dsp_probe.py` from the repository root with the local US ROM. Copy the contents of `native-engine/build/dsp-probe/sd/` to the SD root. Keep both generated audio files private. They contain ROM-derived samples and must stay out of public releases.

Launch **eog-dsp-probe** through Homebrew Launcher with NDSP available. Start at low volume.

1. Select a wave with Left or Right. Press L to hear the decoded PCM and A to hear DSP-ADPCM. B stops playback. Compare attack, noise and pitch at both rates using R. Rates are fixed test settings.
2. Use Up or Down to select a looped wave. Leave loops on and listen for clicks at the transition and over repeated loops. Y toggles looping for the next playback.
3. On a looped wave, press X to select 8 and then 24 voices, pressing A after each change. The active count should hold at the selected number. Check for dropouts and compare with L. START exits.

The test repeats authored loops indefinitely and uses separate zero-history streams for each restart. The single raw PCM wave is excluded. It does not simulate game scheduling, envelopes, positional mixing or effects. The normal launcher still uses its existing PCM path. Record the console model, wave number, rate, voice count and audible issues before integrating playback into the game.
