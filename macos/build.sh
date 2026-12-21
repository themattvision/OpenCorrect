#!/bin/bash
# Builds only in the checkout. No input source activation or login changes.
set -euo pipefail
cd "$(dirname "$0")/.."
[[ "$(uname -s)" == Darwin && "$(uname -m)" == arm64 ]] || { echo "Requires Apple silicon"; exit 1; }
sw_vers
xcodebuild -version
python3 -B tests/mac_bundle.py
out="$(mktemp -d "$PWD/build-mac.XXXXXXXX")"
app="$out/OpenCorrect.app"
res="$app/Contents/Resources"
mkdir -p "$res/dictionaries" "$app/Contents/MacOS"
cp macos/Info.plist "$app/Contents/"
plutil -lint "$app/Contents/Info.plist"
cp LICENSE THIRD_PARTY_NOTICES.md "$res/"
for name in it_IT.txt it_IT_{names,abbreviations,contractions}.txt it_IT_{context,counts,known_counts}.bin; do
    cp "resources/dictionaries/$name" "$res/dictionaries/"
done
echo "a2de805d29ad3327521ba7556f39f298152adbbb2b5761b9300b467dbce28fbe  $res/dictionaries/it_IT_context.bin" | shasum -a 256 -c -
python3 -B tools/expand_italian.py "$res/dictionaries"
xcrun swift macos/Icon.swift "$res/Input.tiff"
flags=(-std=c++20 -arch arm64 -mmacosx-version-min=26.0 -O2 -Wall -Wextra -Isrc/prediction)
frameworks=(-framework AppKit -framework InputMethodKit -framework Carbon -framework QuartzCore)
for src in src/prediction/*.cpp src/common/typing_memory.cpp; do
    xcrun clang++ "${flags[@]}" -c "$src" -o "$out/$(basename "$src").o"
done
xcrun clang++ "${flags[@]}" tests/mac_session.cpp "$out"/*.o -o "$out/session"
"$out/session" "$res/dictionaries/"
python3 -B tests/weero_words.py
xcrun clang++ "${flags[@]}" tests/chat_vocabulary.cpp "$out"/*.o -o "$out/chat"
"$out/chat" "$res/dictionaries/" resources/dictionaries/weero_words.txt
xcrun clang++ "${flags[@]}" tests/writing_tests.cpp "$out"/*.o -o "$out/writing"
"$out/writing" "$res/dictionaries/"
xcrun clang++ "${flags[@]}" -fobjc-arc tests/mac_client.mm "$out"/*.o "${frameworks[@]}" -o "$out/client"
"$out/client" "$res/dictionaries/"
xcrun clang++ "${flags[@]}" tests/typo_regression.cpp "$out"/*.o -o "$out/typo"
"$out/typo" "$res/dictionaries/"
bin="$app/Contents/MacOS/OpenCorrect"
xcrun clang++ "${flags[@]}" -fobjc-arc macos/OpenCorrect.mm "$out"/*.o "${frameworks[@]}" -o "$bin"
lipo "$bin" -verify_arch arm64
codesign --force --sign - --timestamp=none "$app"
codesign --verify --strict --verbose=2 "$app"
"$bin" --check
mkdir -p dist
bundle=OpenCorrect-Weero-macOS-arm64.zip
ditto -c -k --keepParent "$app" "dist/$bundle"
(cd dist && shasum -a 256 "$bundle" > "$bundle.sha256" && shasum -a 256 -c "$bundle.sha256")
echo "Built $app"
