# FDOOM98.EXE のビルド

Linux (WSL も可) でビルドします。

| ツール               | 用途                       |
|----------------------|----------------------------|
| Open Watcom v2、nasm | 本体のビルド               |
| GNU make、bash       | ビルドの実行               |
| C コンパイラ (`cc`)  | `tools/lesplit.c` のビルド |

Open Watcom v2 は `/usr/bin/watcom` か `/opt/watcom` にインストールします。

## ビルド
```
git clone -c core.autocrlf=false -b pc98 https://github.com/tenk-a/FastDoom
cd FastDoom
source fdenv.sh
./build.sh fdoom98.exe -clean
sh tools/split.sh . tools/lesplit.c
```

`FDOOM98.EXE` ができます。

実行には [DOS/32A for PC98](https://github.com/tenk-a/dos32a) の
`DOS32A.EXE` が必要です。
`dos32a/BINW/` にあるので、`FDOOM98.EXE` と同じフォルダにコピーします。
(このブランチの `dos32a/` は、PC/AT 用から PC-98 用に差し替えてあります)

このブランチは PC-98 版で使わない音源、音楽、画面モードを外しているので、
ビルドできるのは `fdoom98.exe` だけです。

## PC-98 用に追加したファイル
| ファイル                                                                     | 内容             |
|------------------------------------------------------------------------------|------------------|
| `FASTDOOM/i_pc98.*`                                                          | 画面表示         |
| `FASTDOOM/ns_pc98.*`                                                         | 効果音           |
| `FASTDOOM/w_pc98.*`                                                          | 面データの先読み |
| `FASTDOOM/hotseg.h` `FASTDOOM/hotpad.asm` `tools/lesplit.c` `tools/split.sh` | EXE の分割       |

## EXE の分割
増設メモリが遅い機種のために、よく使うコードとデータ (約 380KB) を
コンベンショナルメモリに読み込みます。

- `Makefile.gnu` の `HOTOBJS` と `HOTASMS` に並べたモジュールは、コードを
  `HOT_TEXT`、データを `HOT_DATA` セグメントに置きます。
- wlink はコードを 1 つのオブジェクトにまとめてしまうので、64KB の
  パディング (`hotpad.asm`) を入れた EXE もリンクします。`lesplit` は 2 つの
  EXE の差から再配置が必要な呼び出しを見つけ、コードとデータをそれぞれ
  2 つのオブジェクトに分けます。
- `stub32c` の中の DOS/32A の設定を、コンベンショナルメモリを優先して使う
  ように変えます。空きが足りない分は増設メモリに入ります。
