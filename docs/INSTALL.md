# Installing Mobius Selecta

Each zip holds the plugin as VST3 and CLAP (and AU on the Mac) and a standalone app. Install
the formats your DAW uses, then rescan plugins in your DAW. It shows up as **Mobius Selecta 0.4**, an
instrument. Each version has its own name, so a newer version installs next to this one
instead of replacing it.

## Windows

- VST3: copy the `Mobius Selecta 0.4.vst3` folder to `C:\Program Files\Common Files\VST3`
- CLAP: copy `Mobius Selecta 0.4.clap` to `C:\Program Files\Common Files\CLAP`
- The `.exe` runs on its own, with no DAW.

Windows may warn that the file comes from an unknown publisher, because the build is not
signed with a paid certificate. Choose **More info → Run anyway** for the standalone app.

## macOS (Apple Silicon and Intel)

- VST3: copy the `.vst3` to `~/Library/Audio/Plug-Ins/VST3`
- CLAP: copy the `.clap` to `~/Library/Audio/Plug-Ins/CLAP`
- AU (Logic, GarageBand): copy the `.component` to `~/Library/Audio/Plug-Ins/Components`

The build is not notarised by Apple. If macOS refuses to open it, run this once in Terminal,
then rescan:

    xattr -dr com.apple.quarantine ~/Library/Audio/Plug-Ins/VST3/"Mobius Selecta 0.4.vst3"
    xattr -dr com.apple.quarantine ~/Library/Audio/Plug-Ins/Components/"Mobius Selecta 0.4.component"

## Linux

- VST3: copy the `.vst3` folder to `~/.vst3`
- CLAP: copy the `.clap` to `~/.clap`

## Using it

Press play in your DAW (FOLLOW on) or press [ PLAY ] in the plugin. The loop plays as written
on pass A and comes back changed on pass B. The MÖBIUS tab picks how. The plugin plays its
own drum kit and also sends the pattern out as MIDI on channel 10 (General MIDI drum notes),
so you can route it to another drum instrument.
