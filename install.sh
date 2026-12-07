#!/bin/bash
# Install the built plugin. Quit Ableton Live first: replacing a loaded plugin binary breaks it.
set -e
if pgrep -x Live >/dev/null; then echo "Ableton Live is running - quit it first."; exit 1; fi
cd "$(dirname "$0")/build/ARSSpatial_artefacts/Release"
rm -rf ~/Library/Audio/Plug-Ins/VST3/"ARS Spatial.vst3" ~/Library/Audio/Plug-Ins/Components/"ARS Spatial.component"
cp -R "VST3/ARS Spatial.vst3" ~/Library/Audio/Plug-Ins/VST3/
cp -R "AU/ARS Spatial.component" ~/Library/Audio/Plug-Ins/Components/
echo "installed ARS Spatial (VST3 + AU)"
