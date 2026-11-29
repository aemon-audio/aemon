## Aemon Suite

Free, open-source mixing and mastering plugins for Windows (VST3, 64-bit): **Utility, Tune, EQ, De-esser, Compressor, Rider,
Multiband, Transient, Saturation, Low End, Imager, Reverb, Delay, Clipper and Limiter**, and the **Rack** that runs them together on a voice.

### New in 0.4.1
The Rack is in the download; the 0.4.0 download left it out. Nothing else changed.

### New in 0.4.0
**Aemon Rack: the plugins together on your voice, in one window.**
- **Looks:** twelve finished vocal sounds, from Trap lead to Whisper, and As recorded (nothing added). Each is fitted to your voice after its first seconds and comes out about as loud as it went in, so you choose by sound, not by volume. A pad (darker or brighter, closer or further), two faders (held, thrown), and A/B against the voice as recorded.
- **Simple:** your voice drawn large, and six words to shape it: clean, held, bright, warm, wide space, thrown. Touch a word and the part of the voice it acts on lights up before anything moves.
- **Pro:** the whole path, one line per plugin, with meters, solo, mix and delay; every control of every plugin; the Delay and the Reverb as sends; the last 12 seconds drawn with what the open plugin does to them.
- **The plugins agree:** the De-esser knows the EQ added air, the Compressor leaves what the Rider already evened, and the Reverb steps back while the Delay throws. Each agreement is a control your DAW can switch, and each look turns on the ones it uses. With all three off, the Rack is exactly the plugins one after the other.
- **What it hears:** while its window is open, the Rack shows what it hears in the voice: voice, key, tempo from your DAW, breaths, S and loudness.
- The looks delay the sound by about a quarter of a second, which your DAW makes up for: the Rack is for mixing a recorded voice.

Also: **Delay**, loading one of the two throw presets while the sound plays now fades out the echoes of the preset before in 20 ms, so nothing echoes until the next throw. Every other preset sounds exactly as in 0.3.1.

Already have Aemon? Run the new setup over it. It adds the Rack, updates what you have, keeps your presets, and leaves out what you left out.

### Install
1. Close your DAW and run **Aemon-Suite-Setup.exe**.
2. "Windows protected your PC": choose **More info**, then **Run anyway**.
3. "Do you want to allow this app to make changes to your device?": choose **Yes**.
4. Tick the plugins you want, press **Install**, then scan for new plugins in your DAW.

No installer? **Aemon-Suite-VST3.zip** holds the plugins: copy the `.vst3` folders to
`C:\Program Files\Common Files\VST3`.

### Why Windows asks
Aemon is **not signed yet**. A signature tells Windows who made a file. Without one, Windows warns about any new app
that few people have installed, and shows "Unknown publisher". The second question appears because plugins go in the
VST3 folder that every DAW on the computer shares. **Signing is coming soon**: next, we apply for free open-source
signing. Windows may still ask for a few weeks after that.

To check that your download is the real file, compare it with `SHA256SUMS.txt`:

```powershell
Get-FileHash .\Aemon-Suite-Setup.exe
```

### Good to know
The installer replaces the earlier single-plugin test versions, keeps your presets and never closes your DAW.
The plugins collect nothing and never go online.
