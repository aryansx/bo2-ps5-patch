#!/bin/sh
# Needs the ps5-payload-dev SDK: PS5_PAYLOAD_SDK=/path/to/sdk ./build.sh
set -e
cd "$(dirname "$0")"
: "${PS5_PAYLOAD_SDK:?set PS5_PAYLOAD_SDK to your ps5-payload-dev SDK}"
export PS5_PAYLOAD_SDK
CC="$PS5_PAYLOAD_SDK/bin/prospero-clang"
LIBS="-lkernel_sys -lSceSystemService -lSceUserService"
rm -rf out && mkdir -p out
"$CC" -Wall -O1 -DRES=2160 -o out/bo2-patch4k60.elf src/watch.c $LIBS
"$CC" -Wall -O1 -DRES=1440 -o out/bo2-patch1440p60.elf src/watch.c $LIBS
"$CC" -Wall -O1 -DRES=1440 -DHFR -o out/bo2-patch1440p120.elf src/watch.c $LIBS
"$CC" -Wall -O1 -o out/bo2-stop.elf src/stop.c
(cd out && sha256sum *.elf > SHA256SUMS)
ls -l out
