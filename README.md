# FastDoom for PC-98


ほぼほぼ AI (主に Claude Code) 任せの、[FastDoom](https://github.com/viti95/FastDoom)
(viti95、GPL v2) の 勝手 PC-98 移植です。  

PC-386M の 256 色モードで動いているところを見たくて、
ついでに PC-9821 256色と、PC-9801全般の 16色対応。  

- PC-9821: PEGC の 256 色。640x400 に 2x2 で出す。
- PC-386M/386P/486P: 独自の 256 色 (16 色 2 画面 = 8 プレーン) モードを
  64 色 (6プレーン) または 256 色 (8プレーン) で使う。
  640x200 ライン表示で横 2 倍。
- 以外 (あるいは `-16`): PC9801 16 色モードに 2 色の市松のディザで出す。
  640x200 ライン、`-400` で 640x400。
- `-8`: デジタル 8 色モードに 2x2 のディザで出す。`-400` で 640x400。

表示、キー、タイマー、効果音あり。BGM は無し。

## 動作環境

- CPU 386 以上。
- MS-DOS と HIMEM.SYS (EMM386 を組み込むと動かない)。
- メモリ 4MB 以上 (Freedoom は 8MB 以上)。
- ハードディスク。WAD が 2HD フロッピーに入らない。
- [DOS/32A for PC98](https://github.com/tenk-a/dos32a) (`DOS32A.EXE`)。
- DOOM の WAD (ゲームデータ)。別途用意。
  フリーのものなら [Freedoom](https://freedoom.github.io/)。

## インストール

1. [リリース](https://github.com/tenk-a/FastDoom/releases)の `fdoom98.7z` をダウンロードして展開。
2. WAD を `FDOOM98` フォルダにコピー。  
   Freedoom の場合は、[ダウンロードページ](https://freedoom.github.io/download.html)
   の `freedoom-0.13.0.zip` にある `freedoom1.wad` を `FREEDM1.WAD` にリネーム
   してコピー。ほかの WAD のファイル名は [doc/usage.md](doc/usage.md)。
3. `FDOOM98` フォルダを、サブフォルダごと PC-98 のハードディスクにコピー。

| ファイル                               | 中身                                     |
|----------------------------------------|------------------------------------------|
| `FDOOM98.EXE`                          | 本体                                     |
| `DOS32A.EXE`                           | DOS エクステンダ (DOS/32A for PC98)      |
| `FD98.BAT` `FD9821.BAT` `FD386M.BAT`   | 起動バッチ                               |
| `TEXT` `DATA` `LEVELS` `BENCH` `*.TCF` | 本体用データ (FastDoom に入っているもの) |
| `README_orig.txt` `README_orig.jp`     | 元の FastDoom の説明と、その日本語訳     |
| `LICENSE.TXT`                          | GPL v2 (FastDoom)                        |
| `DOS32A.TXT`                           | DOS/32A のライセンス                     |

## 使い方

```
CD C:\FDOOM98
FDOOM98
```

画面モードを指定して起動するバッチもある (FPS を表示する)。

| バッチ   | 画面                                              |
|----------|---------------------------------------------------|
| `FD98`   | 16 色 (どの機種でも使える)                        |
| `FD9821` | PC-9821 の 256 色                                 |
| `FD386M` | PC-386M/386P/486P の 64 色 (-256 をつければ256色) |

`FD386M -potato` のように、解像度変更等のオプションがある。  
オプションの一覧は [doc/usage.md](doc/usage.md)。

## ライセンス

FastDoom まま GPL v2 ([LICENSE](LICENSE))。  
ビルド方法は [doc/build.md](doc/build.md)。

`DOS32A.EXE` は [DOS/32A for PC98](https://github.com/tenk-a/dos32a)。  
`FDOOM98.EXE` にも DOS/32A のスタブが入っている (`DOS32A.TXT`)。  
Copyright (C) 1996-2006 by Narech K.  
This product uses DOS/32 Advanced DOS Extender technology.

## その他

まだ詰めれる余地はあると思うけれど…

PC9821 Ap3 (486 100MHz) は 2,30 台の FPS でまずまず。

PC-386M (64色) 版で 1-3 FPS、ゲームになりませんでした。  
縦横半分にして 4-6 FPS。
potato (8ドット1色) にしても倍にもならず。  
プレーンな VRAM で CPU が 386SX だし、
何より C-Bus メモリ が遅いというのを実感。


-----------------------------------------------------------------------------------------
# FastDOOM
Doom port for DOS, based on PCDoom by @nukeykt. The goal of this port is to make it as fast as possible for 386/486 personal computers.

## FastDOOM vs Original

* Added FPS ingame viewer
* Added FPS calculation after timedemo runs
* Added option to render visplanes (ceiling and floors) without textures
* Added option to render walls without textures
* Added option to render Spectres and invisible objects like real transparent objects (harder to see, a little faster to render)
* Added option to render sky as a flat fixed color
* Added option to render Spectre and invisible objects like the Sega Saturn port did
* Added option to render Spectre and invisible objects like Heretic/Hexen
* New option to show only objects that are not far away from the player. All the enemies are still rendered as they're important
* PC Speaker uses all sounds available (just for fun!)
* New mode for PC Speaker (digitized sound!)
* Disney Sound Source support
* COVOX LPT DAC support
* Adlib OPL2 PCM support
* OPL2LPT and OPL3LPT support
* Tandy 3-voice PCM support (SN76489)
* Creative Music System / Game Blaster support
* Audio-CD music support
* PCM music support (through sound fx device)
* Hercules automap support
* Native Roland MT-32 support (GM + display)
* Roland SC-55 support (display)
* Yamaha TG300 support (display)
* Yamaha MU80 support (display)
* IBM PC Music Feature card support
* ESS ESFM support
* Adlib Gold digital sound support
* Windows Sound System (WSS) support
* Lot's of optimizations to make the game run faster / smoother
* Removed low memory limit (may cause crashes with low RAM)
* New detail level: Potato. It renders the full scene with a quarter width resolution (max 80x200). Much faster rendering, specially on 386 cpu's and slow 8-bit VGA ISA cards.
* Better use of system RAM (full memory allocation)
* Removed network gaming support
* Removed joystick support
* Removed Y mouse movement (move forward/backwards)
* Added autorun support (F12 key)
* Added mono sound support
* Replaced DOS/4GW with DOS/32A providing a good speedup!
* New setup program (FDSetup 2.0, fully open source toolchain)
* New video modes (Mode 13h, MDA, CGA, EGA, Hercules, Text modes, VESA 2.0, Plantronics Colorplus, Sigma Color 400, Hercules InColor, IBM Professional Graphics Controller)
* HiRes VESA video modes support (up to 1600x1200)
* Advanced benchmark support
* Uncapped FPS mode support (frame interpolation, more than 35 fps)
* Next/previous weapon keys
* Mouse buttons can be bound to different actions (Fire, Move Forward/Backward, Strafe, Use, Speed, Previous/Next Weapon or None)
* Secrets completed counter on the automap
* VT100 terminal output support

## DEMO

|        | Doom 1.9 Audio | Doom 1.9 NoAudio | FastDoom 0.2 Audio | FastDoom 0.2 Audio FlatVisplanes | FastDoom 0.2 Audio FlatVisplanes FlatTransparency | FastDoom 0.2 Audio FlatVisplanes Sega Saturn transparency | FastDoom 0.2 NoAudio | FastDoom 0.2 NoAudio flatVisplanes Sega Saturn transparency |
|--------|----------------|-------------------|--------------------|----------------------------------|----------------------------------------------------|-----------------------------------------------------------|-----------------------|--------------------------------------------------------------|
| FPS    | 19.56          | 21.68             | 22.44              | 25.77                            | 25.86                                              | 26.02                                                     | 24.79                 | 29.05                                                        |
| Gain | 100.00%        | 110.20%           | 114.70%            | 131.70%                          | 132.20%                                            | 133.00%                                                   | 126.74%               | 148.52%                                                      |

FastDoom 0.8 Live Demo (Texas Instruments 486DLC @40 MHz, Cirrus Logic GD-5422 ISA):

https://user-images.githubusercontent.com/8323882/147228550-bf93cc50-3c92-4a7a-b84f-65c8bbe1d3a9.mp4

[Full video here](https://www.youtube.com/watch?v=qizwu6dozvc)

## Build instructions

Requirements: Linux or WSL2 on Windows.

1. Install the toolchain:
    - OpenWatcom v2
    - NASM
    - GNU Make (recommended, significantly speeds up builds)
    - A DOS emulator for adding the DOS/32 stub: DOSEMU2 (preferred), DOSBox-X or classic DOSBox
    - 7-Zip (only for `package.sh`)
2. Execute `source fdenv.sh`
3. Build:
    - Single executable: `./build.sh <executable> [parameters]` where "executable" is any of the supported targets (fdoom.exe, fdoomega.exe, fdoomt50.exe, fdm1024r.exe, fdsetup.exe, fdstart.exe, ...) and "parameters" can be any combination of:
        * `-clean`: cleans all generated OBJs before building
        * `-stub`: adds the DOS/32 stub (requires a DOS emulator)
        * `-debug`: generates a debug executable with symbols, traceable stack frames and a .map file; adjust `dbgcfg.h` to your needs
    - All the executables + automatic DOS/32 stubs: `./buildall.sh`
    - Generate a full release package (ZIP): `./package.sh`

Example to build a fresh FastDoom executable ready to use on real hardware:

```
source fdenv.sh
./build.sh fdoom.exe -clean -stub
```

Example to build FDSETUP and FDSTART:

```
source fdenv.sh
./build.sh fdsetup.exe -clean
./build.sh fdstart.exe -clean
```

## Contributors

This project exists thanks to all the people who contribute.

<a href="https://github.com/viti95/FastDoom/graphs/contributors">
<img src="https://contrib.rocks/image?repo=viti95/fastdoom" />
</a>

## Contributing

Feel free to add issues or pull requests here on GitHub. I cannot guarantee that I will accept your changes, but feel free to fork the repo and make changes as you see fit. Thanks!

## License

FastDoom is released under the terms of the [GPLv2 license](https://www.gnu.org/licenses/old-licenses/gpl-2.0.en.html#SEC1).
