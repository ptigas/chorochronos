#!/bin/bash
# Install the built plugins. Quit Ableton Live first: replacing a loaded plugin binary breaks it.
set -e
if pgrep -x Live >/dev/null; then echo "Ableton Live is running - quit it first."; exit 1; fi
cd "$(dirname "$0")/build"
VST3=~/Library/Audio/Plug-Ins/VST3
AU=~/Library/Audio/Plug-Ins/Components
for t in ChoroSource:"Chorochronos Source" ChoroRoom:"Chorochronos Room" ChoroScatter:"Chorochronos Scatter" ChoroRing:"Chorochronos Ring" ChoroDrift:"Chorochronos Drift" ChoroRicochet:"Chorochronos Ricochet" ChoroSwarm:"Chorochronos Swarm" ChoroSpectral:"Chorochronos Spectral" ARSSpatial:"ARS Spatial"; do
  dir="${t%%:*}_artefacts/Release"; name="${t#*:}"
  rm -rf "$VST3/$name.vst3" "$AU/$name.component"
  cp -R "$dir/VST3/$name.vst3" "$VST3/"
  cp -R "$dir/AU/$name.component" "$AU/"
  for b in "$VST3/$name.vst3" "$AU/$name.component"; do
    codesign --force --deep --sign - "$b" 2>/dev/null && codesign --verify --deep --strict "$b"
  done
  echo "installed $name (VST3 + AU)"
done
