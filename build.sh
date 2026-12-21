#!/bin/bash
set -eu
nx=${LIBNX:-build/deps/libnx}/nx
tools=${SWTOOLS:-build/deps/switch-tools}/src
llvm=/opt/homebrew/opt/llvm@21/bin
mkdir -p build/exefs
cc -Wno-pointer-sign "$tools"/{npdmtool,cJSON}.c -o build/npdmtool
cc -Wno-pointer-sign "$tools"/build_pfs0.c -o build/build_pfs0
cc -Wno-pointer-sign "$tools"/{elf2nso,sha256}.c -I/opt/homebrew/include -L/opt/homebrew/lib -llz4 -o build/elf2nso
"$llvm/clang" --target=aarch64-none-elf -Wno-c23-extensions -ffreestanding -fPIC -fvisibility=hidden -ffunction-sections -fdata-sections -Os -Icompat -I"$nx/include/switch" -I"$nx/source" -I"$nx/include" -nostdlib --ld-path=/opt/homebrew/opt/lld@21/bin/ld.lld -Wl,-pie,--gc-sections,-z,max-page-size=4096,-T,"$nx/switch.ld" "$nx"/source/{kernel/{svc.s,mutex.c,event.c},services/{sm,nifm,psc,lbl,omm}.c,runtime/hosversion.c} start.s main.c -o build/module.elf
"$llvm/llvm-readelf" -r build/module.elf | grep 'no relocations'
build/npdmtool module.json build/exefs/main.npdm
build/elf2nso build/module.elf build/exefs/main
out=dist/atmosphere/contents/4200000053574946
mkdir -p "$out/flags"
touch "$out/flags/boot2.flag"
build/build_pfs0 build/exefs "$out/exefs.nsp"
cp "$nx/../LICENSE.md" dist/libnx-LICENSE.md
(cd dist && zip -q -X ../sys-sleep-wifi.zip "${out#dist/}"/exefs.nsp "${out#dist/}"/flags/boot2.flag libnx-LICENSE.md)
