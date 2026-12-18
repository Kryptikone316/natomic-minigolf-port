#!/bin/bash
# Assembles package/ (what goes on the card: "Mini Golf.sh" + minigolf/). Needs build_sf3500.sh output.
set -e
cd "$(dirname "$0")"
BIN=build-sf3500/minigolf.stripped.mipsel
[ -f "$BIN" ] || { echo "build first: ./build_sf3500.sh"; exit 1; }
if grep -q MINIGOLF_HEADLESS "$BIN"; then echo "refusing to package a test build"; exit 1; fi
rm -rf package
P=package/minigolf
mkdir -p "$P/gamedata" "$P/licenses"
cp "package-src/Mini Golf.sh" package/
cp package-src/run.sh package-src/config.txt package-src/README.txt package-src/NOTICE.md package-src/boxart.png "$P/"
cp package-src/licenses/* "$P/licenses/"
cp soundfont/TimGM6mb.sf2 "$P/soundfont.sf2"
cp "$BIN" "$P/minigolf.mipsel"
cat > "$P/gamedata/PUT-MINIGOLF-HERE.txt" <<'EOT'
Copy the original download (minigolf.zip, or the minigolf.exe inside it) into this folder,
then start the port.
Download: https://www.caiman.us/scripts/fw/f325.html
EOT
chmod +x "package/Mini Golf.sh" "$P/run.sh" "$P/minigolf.mipsel"
# nothing of the game may be in the package
if find package -iname '*.mid' -o -iname '*.wav' -o -iname '*.zip' -o -iname '*.exe' -o -iname '*.cca' | grep -q .; then echo "game files found in package/"; exit 1; fi
md5sum "$P/minigolf.mipsel"
echo "package ready: package/"
