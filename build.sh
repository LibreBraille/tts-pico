#!/bin/sh
# Build the Pico provider for Bread OS readers.
#
#   sh build.sh PICO_SRC [OUT]
#
# PICO_SRC is a tree of jpwhiting/svox-pico (the recipe pins the commit).
# OUT defaults to ./dist and receives:
#   provider        static Cortex-A5 hard-float ARM executable, for the reader
#   provider-host   the same program for this machine, used by the tests
#   relink.tar.gz   the ARM objects and a script to relink them against other GNU runtime libraries
#
# Needs Debian gcc/g++ and arm-linux-gnueabihf-gcc/g++ 14.
set -eu
here=$(cd "$(dirname "$0")" && pwd)
pico=$(cd "${1:?usage: sh build.sh PICO_SRC [OUT]}" && pwd)
mkdir -p "${2:-$here/dist}"
out=$(cd "${2:-$here/dist}" && pwd)
mkdir -p "$out/host" "$out/arm"

map="-ffile-prefix-map=$pico=svox-pico -ffile-prefix-map=$here=tts-pico"
cflags="-std=gnu99 -O2 -fwrapv -fno-strict-aliasing -I$pico/lib $map"
armflags='-mcpu=cortex-a5 -mfpu=vfpv3-d16 -mfloat-abi=hard'
for source in "$pico"/lib/*.c; do
    unit=${source##*/}; unit=${unit%.c}
    gcc $cflags -c "$source" -o "$out/host/$unit.o"
    arm-linux-gnueabihf-gcc $cflags $armflags -c "$source" -o "$out/arm/$unit.o"
done

flags="-std=c++17 -O2 -static -fwrapv -fno-strict-aliasing -Wall -Wextra -Werror -Wl,--build-id=none -I$pico/lib $map"
g++ $flags "$here/provider.cpp" "$out"/host/*.o -lm -o "$out/provider-host"
arm-linux-gnueabihf-g++ $flags $armflags -c "$here/provider.cpp" -o "$out/arm/provider.o"
arm-linux-gnueabihf-g++ -static $armflags -Wl,--build-id=none "$out"/arm/*.o -lm -o "$out/provider"

# The provider links the GNU runtime statically, so ship what is needed to relink it.
relink="$out/relink"
rm -rf "$relink"
mkdir -p "$relink/objects"
cp "$out"/arm/*.o "$relink/objects/"
cat > "$relink/relink.sh" <<'EOF'
#!/bin/sh
set -eu
cd "$(dirname "$0")"
${CXX:-arm-linux-gnueabihf-g++} -static -mcpu=cortex-a5 -mfpu=vfpv3-d16 -mfloat-abi=hard -Wl,--build-id=none objects/*.o -lm -o provider
EOF
chmod 755 "$relink/relink.sh"
printf '%s\n' 'Run sh relink.sh with Debian GCC/G++ 14 arm-linux-gnueabihf. Set CXX to a compatible compiler that uses modified GNU runtime libraries. The engine and adapter sources are named by the Source field of the package.' > "$relink/README"
(cd "$relink" && LC_ALL=C sha256sum README relink.sh objects/* > SHA256SUMS)
tar --sort=name --mtime=@0 --owner=0 --group=0 --numeric-owner -C "$relink" -cf - . | gzip -n > "$out/relink.tar.gz"
rm -rf "$relink"
