#!/bin/bash
# Installs the Voice to MIDI Audio Unit for the current user.
cd "$(dirname "$0")" || exit 1
DEST="$HOME/Library/Audio/Plug-Ins/Components"
mkdir -p "$DEST"
rm -rf "$DEST/Voice to MIDI.component"
cp -R "Voice to MIDI.component" "$DEST/" || { echo "Copy failed."; exit 1; }
xattr -dr com.apple.quarantine "$DEST/Voice to MIDI.component" 2>/dev/null
killall -9 AudioComponentRegistrar 2>/dev/null
echo
echo "Installed. Quit and reopen Logic, then look under Audio FX > Audio Units > HC Audio > Voice to MIDI."
