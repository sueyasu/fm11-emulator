# FM-11 Emulator ビルド手順

Linux でソースからビルドするための手順です。通常の利用方法は [README](../README.md) を参照してください。

## 必要なツール

C++17 対応コンパイラー、CMake 3.16 以降、Git、SDL2 開発ライブラリが必要です。Ubuntu / Debian 系の例：

```sh
sudo apt update
sudo apt install build-essential cmake git libsdl2-dev libgl1-mesa-dev \
    libx11-dev libwayland-dev libfontconfig1-dev gettext python3 nasm
```

- Ubuntu 26.04でSDL2開発環境がSDL3互換レイヤーとして提供される場合は、`libsdl2-compat-dev` を使用してください。
- `libx11-dev` / `libwayland-dev`：補助ウィンドウの非モーダルな親子関係に使用（任意）。
- `libfontconfig1-dev` / `gettext`：システムフォントと日本語メッセージカタログに使用（任意）。
- `nasm`：8088/V20 互換ブート ROM の生成。
- LWTOOLS の `lwasm`：6809/6309 互換ブート ROM と表示サブシステム ROM の生成。別途導入し、PATH に追加してください。
- Python 3：回帰テスト、互換フォント生成、配布パッケージ生成などに使用。

Dear ImGui と ImGuiFileDialog は CMake が指定バージョンを取得します。初回構成にはネット接続が必要です。

## ソースの取得

```sh
git clone https://github.com/sueyasu/fm11-emulator.git
cd fm11-emulator
```

## リリース用ビルド

```sh
cmake -S . -B build-release -DCMAKE_BUILD_TYPE=Release -DFM11_BUILD_TESTS=OFF
cmake --build build-release -j"$(nproc)"
```

実行ファイルは `build-release/fm11-sdl` です。テスト・診断専用実行ファイルは生成されません。既存のビルドディレクトリーに残った生成物は自動削除されないため、配布用には新しいディレクトリーを使用してください。

LTO を有効にする場合は構成時に `-DFM11_ENABLE_LTO=ON` を追加します。対応コンパイラーが必要です。

## 互換 ROM

NASM と LWASM が構成時に検出されると、互換ブート ROM および表示サブシステム ROM が `build-release/roms/compatible/` に生成されます。個別に生成することもできます。

```sh
cmake --build build-release --target fm11-compatible-boot6809
cmake --build build-release --target fm11-compatible-boot8088
cmake --build build-release --target fm11-compatible-display
```

互換 ANK・漢字 ROM は、Python 3.10 以降が検出されると、リポジトリ内の `fonts/` から通常の CMake ビルド時に自動生成されます。追加のフォント取得は不要です。個別に生成する場合は `cmake --build build-release --target fm11-compatible-fonts` を実行してください。手動生成する場合は以下のコマンドも利用できます。

```sh
python3 tools/make_compatible_font_roms.py \
  --shinonome-ank fonts/shnm8x16r.bdf \
  --shinonome-kanji fonts/shnmk16.bdf \
  --unscii fonts/unscii-16.hex --k8x12 fonts/k8x12.bdf \
  --output build-release/roms/compatible \
  --provenance build-release/roms/compatible/font-provenance.json
```

詳細は [フォント生成手順](../roms/compatible/FONTS.md) を参照してください。入力フォントの著作権・ライセンス表示は配布時にも保持してください。Ubuntu 24.04 / 26.04 LTS (amd64) 用 deb の作成・検証手順は [PACKAGING.md](PACKAGING.md) を参照してください。

7個の互換 ROM が生成されていれば、インストールせず `./build-release/fm11-sdl`（開発用では `./build/fm11-sdl`）で起動できます。既存設定の `builtin` は実行ファイルの隣の `roms/compatible/` を参照します。作業ディレクトリーには依存せず、インストール済みの別バージョンの ROM も使用しません。ROM の設定項目を省略した場合は、設定ファイルの有無にかかわらず互換 ROM（`builtin`）がデフォルトになります。明示した ROM パスや空欄の指定は維持されます。

設定ファイル例は [EX](../config/fm11emu.conf.example) および [BS](../config/fm11bs.conf.example) を参照し、生成した ROM やディスクのパスを指定します。

```sh
cp config/fm11emu.conf.example fm11emu.conf
# fm11emu.conf の ROM、ディスクなどのパスを編集
./build-release/fm11-sdl --config fm11emu.conf
```

## 開発用ビルドとテスト

```sh
cmake -S . -B build -DCMAKE_BUILD_TYPE=Release -DFM11_BUILD_TESTS=ON
cmake --build build -j"$(nproc)"
ctest --test-dir build --output-on-failure
```

テストの有効・無効は CMake キャッシュに保持されます。開発用では ON、リリース用では OFF を明示してください。

リリース構成の検査（Linux の通常の CMake ビルド環境）：

```sh
python3 tests/check_release_build.py build-release --built
```

## 主な CMake オプション

| オプション | デフォルト | 内容 |
|---|---|---|
| FM11_BUILD_TESTS | OFF | 回帰テスト・診断用ターゲット |
| FM11_ENABLE_LTO | OFF | リンク時最適化 |
| FM11_BUILD_SDL | ON | SDL2 フロントエンド |
| FM11_SETTINGS_GUI | ON | Dear ImGui 設定 GUI |
| FM11_GUI_GETTEXT | ON | GUI のメッセージカタログ |
| FM11_GUI_FONTCONFIG | ON | システムフォント |

依存ライブラリやアセンブラーが未導入の場合は、CMake の構成時メッセージで利用できる機能を確認してください。

詳細な設定・開発者向け資料は [DEVELOPMENT.md](DEVELOPMENT.md) を参照してください。
