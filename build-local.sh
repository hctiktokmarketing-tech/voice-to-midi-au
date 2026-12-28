#!/bin/bash
# Builds the Voice to MIDI Audio Unit on this Mac and installs it for Logic.
# Run:  curl -fsSL https://raw.githubusercontent.com/hctiktokmarketing-tech/voice-to-midi-au/main/build-local.sh | bash
set -e
WORK="$HOME/voice-to-midi-build"
DEST="$HOME/Library/Audio/Plug-Ins/Components"
say_step() { echo; echo "==> $1"; }

say_step "Checking Apple's developer tools"
if ! xcode-select -p >/dev/null 2>&1 || ! xcrun --find clang++ >/dev/null 2>&1; then
  xcode-select --install >/dev/null 2>&1 || true
  echo "Apple's Command Line Tools are not installed yet."
  echo "A window just opened asking to install them. Click Install, wait for it to finish (5 to 15 minutes),"
  echo "then run this same command again."
  exit 0
fi
echo "Found: $(xcode-select -p)"

mkdir -p "$WORK"
cd "$WORK"

say_step "Getting the build tool (CMake)"
if command -v cmake >/dev/null 2>&1; then
  CMAKE="$(command -v cmake)"
else
  if [ ! -x "$WORK/cmake/CMake.app/Contents/bin/cmake" ]; then
    curl -fL --progress-bar -o cmake.tar.gz https://github.com/Kitware/CMake/releases/download/v3.31.6/cmake-3.31.6-macos-universal.tar.gz
    rm -rf cmake && mkdir cmake && tar -xzf cmake.tar.gz -C cmake --strip-components=1 && rm cmake.tar.gz
  fi
  CMAKE="$WORK/cmake/CMake.app/Contents/bin/cmake"
fi
echo "Using: $CMAKE"

say_step "Downloading the plugin source"
rm -rf src
git clone --depth 1 https://github.com/hctiktokmarketing-tech/voice-to-midi-au.git src

say_step "Building (first time takes 5 to 15 minutes, lots of text is normal)"
ARCH="$(uname -m)"
"$CMAKE" -S src -B build -DCMAKE_BUILD_TYPE=Release -DCMAKE_OSX_ARCHITECTURES="$ARCH" > configure.log 2>&1 \
  || { echo "Setup step failed. Last lines:"; tail -25 configure.log; exit 1; }
"$CMAKE" --build build -j "$(sysctl -n hw.ncpu)" > build.log 2>&1 \
  || { echo "Build failed. Errors:"; grep -E "error|Error" build.log | head -25; echo "(full log: $WORK/build.log)"; exit 1; }

COMP="build/VoiceToMidi_artefacts/Release/AU/Voice to MIDI.component"
[ -d "$COMP" ] || { echo "Build finished but the plugin was not produced. See $WORK/build.log"; exit 1; }

say_step "Installing into Logic's plugin folder"
mkdir -p "$DEST"
rm -rf "$DEST/Voice to MIDI.component"
cp -R "$COMP" "$DEST/"
codesign --force --deep -s - "$DEST/Voice to MIDI.component" >/dev/null 2>&1 || true
xattr -dr com.apple.quarantine "$DEST/Voice to MIDI.component" 2>/dev/null || true
killall -9 AudioComponentRegistrar 2>/dev/null || true
sleep 3

say_step "Asking macOS to validate the plugin"
if auval -v aufx V2mi Hcau > auval.log 2>&1; then
  echo "VALIDATION PASSED"
else
  echo "VALIDATION DID NOT PASS. Last lines:"; tail -20 auval.log
fi

echo
echo "Done. Mac: $ARCH, macOS $(sw_vers -productVersion)."
echo "Quit and reopen Logic. The plugin is under Audio FX > Audio Units > HC Audio > Voice to MIDI."
