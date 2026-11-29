# Changelog

## 0.4.1

- The Rack is in the download; the 0.4.0 download left it out.

## 0.4.0

- New: **Aemon Rack**, the plugins together on a voice, in one window. Sixteen plugins in all.
  - **Looks:** twelve finished vocal sounds, from Trap lead to Whisper, and As recorded (nothing added). After the
    first seconds of your voice every look is fitted to it and comes out about as loud as it went in, so none wins by
    being louder.
    A pad (darker or brighter, closer or further) and two faders (held, thrown), and A/B against the voice as recorded.
  - **Simple:** your voice drawn large, and six words to shape it: clean, held, bright, warm, wide space, thrown.
    Touch a word and the part of the voice it acts on lights up.
  - **Pro:** the whole path, one line per plugin, with its meters, solo, mix and delay. Every control of every
    plugin, the Delay and the Reverb as sends, and the last 12 seconds drawn with what the open plugin does to them.
  - **The plugins agree:** the De-esser knows the EQ added air, the Compressor leaves what the Rider already evened,
    and the Reverb steps back while the Delay throws. Each agreement is a control your DAW can switch, and each look
    turns on the ones it uses. All off, the Rack is exactly the plugins one after the other.
  - While its window is open, the Rack shows what it hears in the voice: voice, key, tempo from your DAW, breaths, S
    and loudness.
  - The looks delay the sound by about a quarter of a second, which your DAW makes up for. The Rack is for mixing a
    recorded voice.
- Delay: loading one of the two throw presets while the sound plays now fades out the echoes of the preset before
  in 20 ms, so nothing echoes until the next throw. Every other preset sounds exactly as in 0.3.1.
- Update by running the new setup over the one you have. It adds the Rack and keeps your presets and the plugins
  you chose.

## 0.3.1

- Delay: the two presets that wait for a throw (“Last word: quarter throw” and “Beat fill: bar repeat”) used one to
  two whole processor cores while they waited, measured at 110 to 200 % of one core. The other presets use about 3.5
  %. The Delay emptied its echo memory again on every sample while nothing was thrown. They now cost the same as the
  others (3.1 to 3.5 %), and they sound exactly the same: the output is identical to 0.3.0, to the bit.
- Every plugin: a window you made bigger came back small (60 %) after you closed and opened it, or opened the project
  again. It now keeps its size, and it opens at 100 % the first time.
- Update by running the new setup over the one you have. It keeps your presets and the plugins you chose.

## 0.3.0

- Six new plugins: Tune, Rider, Transient, Low End, Reverb and Delay. Fifteen in all. They passed every test.
- Style presets in every plugin, for vocals and for beats. 130 of them in the first nine. No old preset was changed.
- EQ: fixed a freeze. Closing the EQ while the computer was very busy could hang the DAW, because it stopped a
  background thread by force. This was in 0.1.0 and 0.2.0. If you use the EQ, update.
- A plugin that delays the sound says so: “live” or “mixing” with the milliseconds in the bar at the bottom, and a
  card the first time.
- The installer updates what you have and adds the six new plugins. Anything you left out on purpose stays out.

## 0.2.0

- Five new plugins: De-esser, Multiband, Saturation, Imager and Clipper. Nine in all.
- The installer finds the Aemon plugins you already have, marks them as updates and adds the new ones.
- Presets in the De-esser and the Multiband set themselves to your sound.
- Build: pluginval only finished for the first plugin (the step did not wait for it). It now runs for all nine and stops the
  build if one fails. The four plugins in 0.1.0 had passed it locally.
- EQ: clearer description for "808: audible on phone speakers".

## 0.1.0

First public release.

- Utility, EQ, Compressor and Limiter (VST3, Windows 64-bit).
- One installer for all four, and a ZIP.
- Not signed yet. Windows asks for confirmation when installing.
