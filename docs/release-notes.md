## Aemon Suite

Free, open-source mixing and mastering plugins for Windows (VST3, 64-bit): **Utility, Tune, EQ, De-esser, Compressor, Rider,
Multiband, Transient, Saturation, Low End, Imager, Reverb, Delay, Clipper and Limiter**.

### New in 0.3.1
Two fixes. Nothing else changed.
- **Delay: the throw presets no longer use up the processor.** "Last word: quarter throw" and "Beat fill: bar repeat" used one to two whole processor cores while waiting for a throw (measured 110 to 200 % of one core; the other presets use about 3.5 %). They now cost the same as the others, and the sound is identical to 0.3.0, to the bit.
- **Every plugin keeps its window size.** A window you made bigger came back at 60 % after closing and opening it, or after opening the project again. It now keeps its size, and opens at 100 % the first time.

Already have Aemon? Run the new setup over it. It updates what you have, keeps your presets, and leaves out what you left out.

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
