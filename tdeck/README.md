# PodTube for LilyGO T-Deck Plus

ESP32-S3 の携帯端末 **LilyGO T-Deck Plus** で動く、PodTube のネイティブ(C++)クライアントです。
画面と機能は [PodTube PWA](../web/) と [M17 版](../m17/README.md) に合わせてあり、**サーバーの `api.cgi` をそのまま使います**。
映像と音声はサーバーで変換して 1 本のストリーム(PTAV)で受け取るので、端末側で H.264 はデコードしません。

> 非公式の YouTube クライアントです。YouTube / Google とは無関係です。YouTube 側の仕様変更で動かなくなることがあります。
> このファームウェアを書き込むと、ボードに入っていた Linux は消えます。

設計は [DESIGN.md](./DESIGN.md) にあります(PTAV の形式は §3.1)。

## 概要

| 項目 | 内容 |
|---|---|
| 形式 | ネイティブのファームウェア(Arduino core 3.x / PlatformIO)。Linux は動きません |
| 映像 | サーバーが JPEG にして送ります(既定は 320×180・30 fps。大きさ・フレームレート・JPEG 品質は設定で変えられます) |
| 音声 | 22.05 kHz・モノラルの IMA-ADPCM(既定)。端末でデコードして I2S(MAX98357A)へ出します |
| 通信 | API は TLS の 1 本。映像と音声は、アクセスキー無しの平文 HTTP でサーバーの中継を使います。サムネイルは YouTube の画像サーバーから平文 HTTP で直接取ります |

## 必要なもの

- LilyGO **T-Deck Plus**(ESP32-S3FN16R8: フラッシュ 16 MB、PSRAM 8 MB OPI)
- **PlatformIO**(`python -m platformio`)。ツール用に Python 3(`pyserial`)。テスト用の画像を作るには Pillow
- Wi-Fi(2.4 GHz)
- PodTube サーバーのアドレスとアクセスキー(サーバーの設定は[リポジトリ直下の README](../README.md) の「運用」を参照)
- ホストのテスト(`tools/native_test.sh`)は、WSL か Linux の g++ で動きます。先にファームウェアを 1 回ビルドしてください(JPEGDEC のソースを `.pio/libdeps` から使います)

## 設定

1. `include/config.example.h` を `include/config.h` にコピーします。
2. `config.h` に、サーバー(`PODTUBE_BASE_URL`)、アクセスキー(`PODTUBE_ACCESS_KEY`)、言語と地域(`PODTUBE_HL` / `PODTUBE_GL`)を書きます。Wi-Fi は、必要なら `PODTUBE_WIFI_SSID` / `PODTUBE_WIFI_PASSWORD` を書きます。

`config.h` の値は、端末にまだ保存されていない設定だけを埋めます(画面で後から変えた値は残ります)。Wi-Fi は `config.h` の網を優先網として登録します。
`config.h` はアクセスキーと Wi-Fi のパスワードを含むので、**Git に入れないでください**(`.gitignore` で除外しています)。

## ビルドと書き込み

### ビルド

`tdeck/` を基準にして実行します。

```
python -m platformio run -d tdeck -e tdeck
```

成果物は `tdeck/.pio/build/tdeck/` に出ます(`bootloader.bin`、`partitions.bin`、`firmware.bin`)。

### 書き込み

`COMx` は実際のポート名に置き換えてください。`tdeck/` を基準にして実行します。

```
python -m esptool --chip esp32s3 --port COMx --baud 921600 write_flash 0x0 .pio/build/tdeck/bootloader.bin 0x8000 .pio/build/tdeck/partitions.bin 0x10000 .pio/build/tdeck/firmware.bin
```

### 完全消去

設定と保存データを消してから書き直したいときに使います。

```
python -m esptool --chip esp32s3 --port COMx erase_flash
```

フラッシュ全体が消えるので、Wi-Fi とサーバーの設定、履歴、登録チャンネル、後で見る、検索履歴、サインインの情報が消えます。SD カードの中身は消えません。

### バックアップ

書き込むとボードの Linux は上書きされます。書き込む前に、今のフラッシュ全体(16 MB)を読み出して保存してください。元に戻すには、この保存したイメージが要ります。

```
python -m esptool --chip esp32s3 --port COMx read_flash 0 0x1000000 backup-16MB.bin
```

### パーティション(`partitions.csv`)

| 名前 | 種類 | オフセット | サイズ | 内容 |
|---|---|---|---|---|
| nvs | data / nvs | 0x9000 | 20 KB | 設定(Preferences、名前空間 `podtube`) |
| phy_init | data / phy | 0xE000 | 4 KB | 無線の初期化データ |
| factory | app | 0x10000 | 7 MB | ファームウェア |
| littlefs | data / littlefs | 0x710000 | 約 8.9 MB | 履歴などの JSON(`/store.json`) |

### 初回起動

保存された Wi-Fi の網が無ければ Wi-Fi 設定、アクセスキーが無ければサーバー設定を開き、そうでなければホームを開きます。

## 操作

トラックボールは ↑↓←→、中央(CLICK)は決定(Enter と同じ)です。Backspace と ESC は戻る操作です。
文字キーは大文字・小文字のどちらでも効きます(画面の表示は大文字)。Sym キーを単独で押すと Tab になります。
Sym+Enter と M キーは、一覧で動画メニューを開きます。

文字を入力していない画面では、次のキーが使えます。

| キー | 動き |
|---|---|
| H | ホーム |
| S または / | 検索 |
| L | ライブラリ |
| P | 再生中の動画名(トースト) |
| , | 設定 |

### 画面ごと

| 画面 | 操作 |
|---|---|
| ホーム | ←→ = チップ(ジャンル)。↓ で一覧へ、一覧の先頭で ↑ でチップへ。チップ上で Enter = 読み込み。一覧で Enter = 開く。末尾まで行くと続きを読み込みます。R = 更新(履歴にある動画を後ろへ回します)。M = 動画メニュー |
| 検索 | 文字を入力。Tab = かな入力の切り替え(ローマ字 → かな)。↑ で候補・履歴へ(候補の上で ↑↓ = 選択、Enter = 検索、Backspace = 入力欄へ)。Enter = 検索。YouTube の動画 URL を入れると、その動画を開きます。空欄で Backspace・ESC = 戻る |
| 結果 | ↑↓ = 一覧、Enter = 開く、F = 絞り込み(並び順・日付・種類・長さ)、R = 再読み込み、M = 動画メニュー |
| 再生(全画面) | Enter・Space = 再生と一時停止。←→ = 10 秒シーク。↑↓ = 音量 1 %(同じ向きを 400 ms 以内の間隔で 10 回以上押すと、5 % 刻み)。M = メニュー(下の表)。I = 情報ページへ。N = 次の動画。Backspace = 戻る(再生は止まります) |
| 再生(情報ページ) | ↑↓ = 項目。←→ = ボタン(高評価・後で見る・ダウンロード・共有・字幕)またはチャンネル行(開く・登録)。Enter = 決定。C = コメント。N = 次の動画。M = 関連動画の動画メニュー。R = 再試行(読み込みに失敗したとき)。Backspace = 再生画面へ戻る |
| 再生の終わり | 関連動画の先頭へ 5 秒後に進みます。Enter = 今すぐ再生。Backspace = 戻る |
| 再生(M メニュー) | ↑↓ = 選択、Enter = 決定、Backspace = 1 つ上へ、M = 閉じる。項目は、字幕(オフ・トラックの選択・日本語への翻訳)、画質(30・24・20・15・12 fps)、音声のみ(オン・オフ)、後で見る、チャンネル、共有、閉じる |
| ショート | ↑ = 前、↓ = 次(末尾で続きを取得)。Enter・Space = 一時停止。R = 再読み込み。Backspace = 戻る |
| チャンネル | ←→ = タブ、↑↓ = 一覧、Enter = 開く、R = 再読み込み、M = 動画メニュー |
| 再生リスト | A = 先頭から連続再生。R = 再読み込み。↑↓・Enter・M は一覧と同じ |
| ライブラリ | ↑↓ = 選択、Enter = 開く(履歴・後で見る・登録チャンネルの新着・登録チャンネル・ダウンロード・設定・ログイン・このアプリについて) |
| 履歴 | ↑↓ = 選択、Enter = 再生(Sym+Enter = メニュー)、D = 削除、C = 全消去(Enter で確定、Backspace で取り消し。登録・後で見る・検索履歴は残ります)、P = 履歴の記録を一時停止と再開、R = 更新、M = メニュー |
| 後で見る | ↑↓ = 選択、Enter = 開く、D = 削除、R = 更新 |
| ダウンロード | ↑↓ = 選択、Enter = オフライン再生、D = 削除、R = 更新。再生中は Enter・Space = 一時停止、←→ = 10 秒、Backspace = 停止して一覧へ |
| 登録チャンネル | ↑↓ = 選択、Enter = チャンネルを開く、I = SD カードの `/podtube` からインポート、R = 更新 |
| 登録チャンネルの新着 | ↑↓・Enter・M は一覧と同じ。R = 再読み込み |
| 設定 | ↑↓ = 項目、←→ = 値を変える、Enter = 開く(Wi-Fi・サーバー・タッチ調整・ハードウェアテスト・診断・このアプリについて)または値を切り替える、R = 再構築、Backspace = 戻る |
| ログイン | Enter = 機器コードを発行。サインイン中の Enter はサインアウト。R = 再試行。Backspace = 戻る(待機中はキャンセル) |
| Wi-Fi 設定 | 一覧: ↑↓ = 選択、Enter = パスワード入力へ、R = 再スキャン。入力: 文字を入力、Backspace = 1 字消す(空なら一覧へ)、ESC = 一覧へ、Space = 空白、Enter = 接続 |
| サーバー設定 | ↑↓ = 項目(URL・キー・言語・地域)、文字を入力、Enter = 保存、Tab = 接続テスト、ESC = 保存して戻る。空欄で Backspace = 戻る |
| コメント | ↑↓ = スクロール(末尾で続きを読み込み)、R = 再読み込み、Backspace = 戻る |
| 診断 | R = 実行、↑↓ = スクロール、Backspace = 戻る |
| タッチ調整 | ↑↓ = 項目、Enter・Space = 切り替え(XY の入れ替え、X の反転、Y の反転) |
| ハードウェアテスト | 押したキー・トラックボール・タッチを表示。Enter・クリックで短いビープ。M = SD カードのマウント。Backspace = 戻る |

## 機能一覧

- **ホーム**: チップ(ジャンル)、おすすめ、続きの読み込み、更新。
- **検索**: ローマ字からかなへの入力、候補と検索履歴、YouTube の動画 URL の直接再生。
- **動画の情報**: 概要(展開)、高評価(サインイン時)、後で見る、ダウンロード、共有(youtu.be の URL を表示)、チャンネル(開く・登録)、コメント、関連動画。
- **字幕**: M メニューと情報ページのボタンから。オフ、トラックの選択、日本語への翻訳。字幕は映像の上に重ねて描きます。
- **画質と音声**: M メニューで 30・24・20・15・12 fps に切り替え(再生位置は保たれます)。音声のみに切り替えられます。
- **チャンネル・再生リスト・ショート**: チャンネルのタブ(ホーム・動画・再生リスト)、再生リストの連続再生、ショートの縦送り。
- **ライブラリ**: 履歴(200 件まで)、後で見る、登録チャンネルの新着、登録チャンネル、ダウンロード。登録チャンネルは端末の中で管理し、SD カードの `/podtube/*.txt` から取り込めます。取り込めるのは、Takeout の CSV、NewPipe・Piped・FreeTube の JSON、OPML、UC で始まるチャンネル ID を含むテキストです。
- **ダウンロード**: 動画を SD カードに保存して、オフラインで再生します(端末専用の PTAV 形式。1 本ずつ)。
- **Google ログイン**: 機器コードを文字と QR コードで表示します。承認は google.com/device で行います。サインアウトもできます。
- **設定**: 言語(日本語・英語)、地域、明るさ、キーボードのバックライト、自動スリープ(0〜60 分)、既定のモード(動画・音声のみ)、音量、動画サイズ(320×180・240×135・160×90)、フレームレート(10・12・15・20・24・30)、JPEG 品質(中・高・低)、音声のレート(16・22.05・32・44.1 kHz)、Wi-Fi(5 件まで)、サーバー、履歴の一時停止、タッチ調整、ハードウェアテスト、診断。

## 仕組み

- **タスク**: UI は Arduino の `loop()`(core 1)で動きます。JSON の通信は `net_api` ワーカー(core 0)で行い、結果は UI のキューで受け取ります。
- **再生のタスク**: `av_net`(core 0、読み込みと ADPCM の展開)、`av_audio`(core 1、最も高い優先度で I2S へ書く)、`av_video`(core 1、JPEG の復号と LCD への転送)の 3 つです。
- **メモリ**: 320×240 の RGB565 フレームバッファを 1 枚、PSRAM に置きます。JSON・サムネイル・再生のリングバッファも PSRAM を使います。内部 RAM は TLS とスタックに使います。
- **映像の表示**: JPEG は MCU の行ごとに復号し、できた帯から LCD へ SPI の DMA で送ります(既定 80 MHz。`PT_LCD_WRITE_HZ` で変えられます)。復号には JPEGDEC の ESP32-S3 SIMD の色変換を使います。
- **フレームの予算**: 30 fps では 1 フレームが 33 ms です。2026-11-21 の実機の測定では、30 fps の再生で復号が 28〜29 ms でした。余裕が少ないので、遅れが続くと自動で下げます(下の「段階的な低下」)。
- **映像の品質**: 24 fps 以上では、JPEG の `q`(ffmpeg の `-q:v`。大きいほど低画質)を 10 以上にします。帯域を抑えるためです。映像は約 110 KB/s、音声の ADPCM は約 11 KB/s です。
- **先読み**: 読み込みは再生位置の 6 秒先までです。
- **段階的な低下**: 5 秒ごとの窓で、期限に来たフレームの 10 % を超えて遅れた・復号に失敗したことが 2 回続くと、30 → 24 → 20 → 15 → 12 fps へ下げます。1 回の再生で最大 4 回です。12 fps より下げることはありません。
- **再接続**: 通信の切断、15 秒間データが来ないこと、セッションの失効(HTTP 410)のどれかが起きたら、読み込み位置から `av/` をつなぎ直します。平文 HTTP なので、TLS の握手はやり直しません。
- **中継**: `api.cgi/av/<sid>`(PTAV)と `api.cgi/img?u=`(画像)は平文 HTTP で、アクセスキーを使いません(セッション ID が鍵の役目をします)。サムネイルは `i.ytimg.com` から直接取ります。`/ytc/` のアバターだけは、サーバーの画像中継を通します。
- **保存データ**: 履歴(200 件まで)、登録チャンネル、後で見る、検索履歴(30 件まで)を LittleFS の `/store.json` に保存します。一時ファイルに書いてから入れ替えます。設定は NVS に保存します。
- **SD カード**: ダウンロードは `/podtube/downloads/<動画ID>.ptav` と、その `.idx`(シーク用の索引)、`manifest.json` に保存します。
- **履歴の書き込み**: 再生中は書きません。一時停止の 200 ms 後、画面を離れたとき、動画が終わったとき、別の動画に入れ替わったときだけ書きます。フラッシュの書き込み中は映像が止まるためです。
- **PSRAM のスタックのタスク**: `av_video` は PSRAM のスタックで動くので、フラッシュ(NVS・LittleFS)、SD、設定には触れません。フラッシュの書き込み中は PSRAM が読めず、IDF がアサートで止まるためです。
- **音量**: 音量はソフトウェアで掛けます(既定 60 %。保存されます)。

## 開発とテスト

以下のコマンドは `tdeck/` で実行します。

### ホストの単体テスト

```
wsl -d Ubuntu -- bash /mnt/c/<リポジトリ>/tdeck/tools/native_test.sh
```

ASan・UBSan 付きで、UTF-8、かな、PTAV、ADPCM、時計、JSON の解析、保存データ、サインインの待機などのテストと、JPEG の復号の試験を実行します(2026-11-22 時点で 191 件)。
JPEG の試験は合成画像だけを使います(`fixtures/video/` の `smooth`・`texture`・`selftest`)。参照画像は `make_video_reference.py` で作ります。`fixtures/video/frame_*` があると、テストは実行前に止まります。

### 映像のテスト素材

- `python -I test/native/make_video_reference.py`: `smooth` と `texture` の JPEG、参照の PPM、`manifest.json` を作ります(PIL が必要)。
- `python test/native/make_jpeg_selftest.py`: ボードの自己診断の画像と `src/player/jpeg_selftest_data.h` を作ります(WSL で実行)。作り直すと、実機の自己診断の基準も変わります。
- `python -I test/native/fetch_video_fixtures.py`: 実サーバーの映像フレームを `fixtures/video-local/` に保存します。第三者の映像なので、git 管理外の場所にだけ保存し、公開しないでください。

### デバイス試験

```
python tools/device_test.py COMx device-tests/tour.txt --out device-shots
```

シナリオは `smoke`、`setup`、`home`、`search`、`settings`、`hardware`、`play`、`tour` です。`tour` は全画面を順に撮り、最後に 3 列の 1 枚にまとめます。シナリオの書式(`key`、`keys`、`text`、`open`、`nav`、`search`、`wait`、`shot`、`contact`、`state`、`api`)は `tools/device_test.py` の冒頭に書いてあります。`device-shots/` は git 管理外です。

画面だけを撮るときは `python tools/screenshot.py COMx out.png` を使います(`--reset` で esptool のリセットをしてから撮ります)。

### シリアルコマンド

ポートは DTR と RTS を下げたまま開くので、開いただけでは再起動しません。再起動は esptool の `flash-id` だけです。`tools/ser_shell.py COMx --send "KEY CLICK" --wait 3` のように送ります。

| コマンド | 応答と内容 |
|---|---|
| `SHOT` | `SHOT 320 240 2` に続けて、バックバッファを RGB565 のビッグエンディアンで送る。全画面の再生は LCD に直接描くので、再生中の SHOT は直前の UI 画面になる |
| `STATE` | `STATE wifi= busy= stack= screen= heap= psram=` を返す |
| `KEY <キー>` | 1 キーを入れる(応答なし) |
| `KEYS <キー> ...` | 複数のキー(最大 24 個)。画面が処理してから `OK` |
| `TEXT <ASCII>` | 1 文字ずつ入力する(空白は SPACE)。`OK` |
| `OPEN <動画ID>` | 動画を開く。`OK` |
| `NAV home \| search \| library \| settings` | 画面へ移る。`OK` |
| `SEARCH <語>` | 検索結果を開く。`OK` |
| `API …` / `HTTPGET …` / `THUMB …` | 通信のデバッグ |
| `VSWAP [0 \| 1]` | 映像の画素のバイト順を切り替える(A/B の試験用) |

キー名は `UP` `DOWN` `LEFT` `RIGHT` `CLICK` `ENTER` `BACKSPACE`(`BACK`)`SPACE` `TAB` `ESC` `SHIFT` `SYM` `MIC` です。1 文字はその文字として入ります。

### JPEG の自己診断

```
PLATFORMIO_BUILD_FLAGS=-DJPEG_SELFTEST=1 python -m platformio run -d tdeck -e tdeck
```

bash では上のように 1 行で実行します。PowerShell では、先に `$env:PLATFORMIO_BUILD_FLAGS = '-DJPEG_SELFTEST=1'` を実行してから、`python -m platformio run -d tdeck -e tdeck` を実行します。

起動ログに `jpeg selftest: ...` の行が出ます。`PASS` なら、SIMD の色変換は正しく動いています。`FAIL` のときは、`-DNO_SIMD` を付けて作り直してください。

### サーバー側の試験(リポジトリ直下の `tests/`)

- `python tests/ptav_check.py <APIのURL> <キー> [--fps 30] [--acodec adpcm]`: 実際の PTAV のストリームを通して検査します。
- `python tests/img_relay_check.py`: 画像中継の検査です(オフラインで 55 項目)。`--live [URL]` を付けると、実際のアバターの URL でも確かめます。

## 既知の制限・未確認

- **未修正の不具合(M キーのかな切り替え)**: コードを読むと、Mic キーは押したときと離したときの 2 回 `K_MIC` を送り、検索画面はそのたびに切り替えるので、効きません。かな入力は Tab(Sym を単独で押す)で切り替えてください。実機での再現は未確認です。
- **電池**: 充電の検出は電圧からの推定です(充電を知らせるピンが無いため)。ゆっくりした充電や満充電は、「充電していない」と判定されることがあります。
- **Google ログイン**: 承認の通し(コードの承認から、端末でのサインイン完了まで)は実機で未確認です。サインイン後の、おすすめ・履歴・登録への反映も未確認です。
- **ダウンロード**: 1 本ずつです。保存を途中で止める操作は画面にありません(取り消しの処理はありますが、画面からは呼んでいません)。保存は端末専用の PTAV 形式で、PC では再生できません。保存時の画質は設定値のままです(再生時の `q=10` の上限は掛けません)。
- **再生の止まり方**: 再生画面を離れると、映像も音声のみも止まります。バックグラウンドでの再生には対応していません。
- **タッチ**: タッチの座標は取れますが、画面の操作には使っていません(ハードウェアテストで表示するだけです)。
- **長時間の再生**: 連続再生の安定性は未確認です。
- **シミュレータ**: PC 上で画面を描くホスト用シミュレータは、生成物や実データを含み、現状ではビルドも通らないため、リポジトリには含めていません。

## ライセンス

このプロジェクトは MIT License です(リポジトリ直下の `LICENSE.podtube-ios12.txt` と同じ)。
同梱・依存: LovyanGFX(FreeBSD License)、ArduinoJson(MIT License。`test/native/vendor/` に同梱)、JPEGDEC(Apache-2.0)。
