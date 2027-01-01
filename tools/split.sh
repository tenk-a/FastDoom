#!/bin/sh
# split.sh FASTDOOM_TREE LESPLIT.C: split the built FDOOM98.EXE to load the hot part below 640KB
set -e
C=$(cd "$(dirname "$2")" && pwd)/$(basename "$2")
cd "$1"
command -v wlink > /dev/null || . ./fdenv.sh > /dev/null
cd FASTDOOM
${CC:-cc} -O2 -Wall -o lesplit "$C"
nasm -f obj -o hotpad.obj hotpad.asm
sed 's/^name fdoom/name fdpad/; s/^file ns_dpmi/file hotpad.obj\nfile ns_dpmi/' fdoom.lnk > fdpad.lnk
wlink @fdpad.lnk > fdpad.log || { cat fdpad.log; exit 1; }
./lesplit ../FDOOM98.EXE fdoom.exe fdoom.map fdpad.exe fdpad.map
