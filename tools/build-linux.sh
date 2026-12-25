#!/bin/bash
# build-linux.sh [SDK source folder]: builds the SDK with our renderer into sdk/linux-amd64, then the program into
# out/build/linux-amd64/Release. Needs clang 20, CMake, Ninja and tools/build-game-compiler.sh done once. Released builds
# are made on Ubuntu 20.04, so that they run on older systems.
set -e
version=v0.15.0 commit=0a5135fadf3befbf7782a7417cef68c730c5b443
root=$(cd "$(dirname "$0")/.." && pwd)
source=${1:-$root/build-sdk/source}
one=(-DCMAKE_CONFIGURATION_TYPES=Release -DCMAKE_DEFAULT_CONFIGS=Release -DCMAKE_DEFAULT_BUILD_TYPE=Release)
link=(-DCMAKE_EXE_LINKER_FLAGS=-pthread -DCMAKE_SHARED_LINKER_FLAGS=-pthread -DCMAKE_MODULE_LINKER_FLAGS=-pthread)
flags() { echo "-DCMAKE_C_FLAGS=-march=x86-64-v2 -ffile-prefix-map=$1=."; echo "-DCMAKE_CXX_FLAGS=-march=x86-64-v2 -ffile-prefix-map=$1=."; }

[ -f "$source/CMakeLists.txt" ] || git clone --depth 1 --branch $version --recurse-submodules --shallow-submodules https://github.com/rexglue/rexglue-sdk "$source"
[ "$(git -C "$source" rev-parse HEAD)" = $commit ] || { echo "$source is not ReXGlue SDK $version"; exit 1; }
git -C "$source" checkout -- src include && git -C "$source/thirdparty/sdl3" checkout -- src
for f in "$root"/gpu/sdk-changes/*.patch; do tr -d '\r' < "$f" | git -C "$source" apply --ignore-whitespace -; done
for f in "$root"/gpu/*.cpp "$root"/gpu/*.h; do tr -d '\r' < "$f" > "$source/src/gpu/xenos/vulkan/$(basename "$f")"; done

mapfile -t f < <(flags "$source")
(cd "$source" && cmake --preset linux-amd64 -DCMAKE_C_COMPILER="${CC:-clang-20}" -DCMAKE_CXX_COMPILER="${CXX:-clang++-20}" "${f[@]}" \
  -DREXGLUE_BUILD_TESTS=OFF "${one[@]}" "${link[@]}" -DCMAKE_INSTALL_PREFIX="$root/sdk/linux-amd64" &&
  cmake --build out/build/linux-amd64 --config Release && cmake --install out/build/linux-amd64 --config Release > /dev/null)
mapfile -t f < <(flags "$root")
cd "$root"
cmake --preset linux-amd64 "${f[@]}" "${one[@]}" "${link[@]}" -Drexglue_DIR="$root/sdk/linux-amd64/lib/cmake/rexglue" \
  "-DGW2_VERSION_ADDITION=${GW2_VERSION_ADDITION--dev}"
cmake --build out/build/linux-amd64 --config Release
echo "Built out/build/linux-amd64/Release/vector_evolved"
