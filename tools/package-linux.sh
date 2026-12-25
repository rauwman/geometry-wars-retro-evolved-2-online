#!/bin/bash
# package-linux.sh --appimagetool FILE --runtime FILE [--online-url https://host] [--addition -test1] [--sdk-source DIR]
# Builds out/package/VectorEvolved-v<version>-x86_64.AppImage and .tar.gz with their .sha256 files. The two files are the
# tool and the runtime of https://github.com/AppImage (appimagetool, type2-runtime). The release signature key comes from
# the environment variable GW2_RELEASE_KEY and is optional. Released builds are made on Ubuntu 20.04.
set -e
root=$(cd "$(dirname "$0")/.." && pwd); cd "$root"
while [ $# -gt 0 ]; do
  case $1 in
    --appimagetool) tool=$(readlink -f "$2");; --runtime) runtime=$(readlink -f "$2");; --online-url) url=$2;;
    --addition) addition=$2;; --sdk-source) source=$2;; *) echo "Unknown: $1"; exit 1;;
  esac; shift 2
done
[ -f "$tool" ] && [ -f "$runtime" ] || { sed -n '2,5p' "$0"; exit 1; }
[ -z "$url" ] || [[ $url =~ ^https://[^/]+$ ]] || { echo "The server is https://<host>"; exit 1; }
version=$(sed -n 's/^project(vector_evolved VERSION \([0-9.]*\).*/\1/p' CMakeLists.txt)$addition
name=VectorEvolved-v$version-x86_64; out=$root/out/package; stage=$out/$name

# Always from nothing, so neither a key nor a setting of an earlier build stays.
rm -rf out/build/linux-amd64 "$stage"
GW2_ONLINE_URL=$url GW2_VERSION_ADDITION=$addition bash tools/build-linux.sh ${source:+"$source"}
mkdir -p "$stage/program" "$stage/fallback" "$stage/licenses"
cp -r out/build/linux-amd64/Release/. "$stage/program/"
rm -rf "$stage/program/logs"
strip --strip-unneeded "$stage"/program/*.so* "$stage/program/vector_evolved" "$stage/program/rexglue"
cp -L "$("${CXX:-clang++-20}" -print-file-name=libstdc++.so.6)" "$("${CXX:-clang++-20}" -print-file-name=libgcc_s.so.1)" "$stage/fallback/"
cp packaging/linux/AppRun "$stage/AppRun"; chmod 755 "$stage/AppRun"
cp packaging/linux/vector-evolved.desktop "$stage/"; cp packaging/icon.png "$stage/vector-evolved.png"; cp packaging/steam-background.jpg "$stage/"
# Direct3D 12 and V-sync are for Windows only, as in our own launcher.
python3 -c 'import json, sys
profile = json.load(sys.stdin)
profile["settings"] = [one for one in profile["settings"] if one["id"] not in ("vsync", "graphics")]
json.dump(profile, sys.stdout, indent=2)' < recomplauncher.json > "$stage/recomplauncher.json"
cp -r sdk/linux-amd64/licenses "$stage/licenses/ReXGlue-SDK"
cp LICENSE LICENSE-EXCEPTION.txt packaging/licenses/LLVM-LICENSE.txt "$stage/licenses/"; cp third_party/miniz/LICENSE "$stage/licenses/miniz-LICENSE.txt"
cp /usr/share/doc/libstdc++6/copyright "$stage/licenses/GCC-runtime-copyright.txt"
system="- GCC's C++ runtime (fallback/), under the GPL 3 with the GCC Runtime Library Exception: GCC-runtime-copyright.txt"
text() { sed -e "s/@VERSION@/$version/; s/@PROGRAM@/$3/" -e "s|@SYSTEM@|$system|" "$1" | tr -d '\r' > "$2"; }
text packaging/README.txt "$stage/README.txt" "the AppImage, or AppRun in this folder"
text packaging/licenses/README.txt "$stage/licenses/README.txt" ""

# What the released builds may ask of a system: nothing newer than the C library of Ubuntu 20.04.
newest=$(for f in "$stage"/program/*.so* "$stage/program/vector_evolved" "$stage/program/rexglue" "$stage/program/compiler/gw2cc"; do
  objdump -T "$f" 2>/dev/null | grep -o 'GLIBC_[0-9.]*'; done | sort -uV | tail -1)
[ "$(printf '%s\nGLIBC_2.31\n' "$newest" | sort -V | tail -1)" = GLIBC_2.31 ] || { echo "The program needs $newest"; exit 1; }
if find "$stage" -type f | grep -E '\.(xex|gw2r|key|log)$|gw2_game'; then echo "These files do not belong in a package"; exit 1; fi
if grep -rlF "$root" "$stage"; then echo "These files hold the path of this computer"; exit 1; fi

ARCH=x86_64 "$tool" --appimage-extract-and-run --no-appstream --runtime-file "$runtime" "$stage" "$out/$name.AppImage" > /dev/null
tar czf "$out/$name.tar.gz" -C "$out" --owner=0 --group=0 "$name"
cd "$out"; sha256sum "$name.AppImage" > "$name.sha256"; sha256sum "$name.tar.gz" > "$name.tar.gz.sha256"
ls -la "$name".*; echo "Needs $newest"
