# M88gn API

M88gnを外のプログラムから動かすHTTPのAPIです。形式の細かい決まりは[api.yaml](api.yaml)（OpenAPI 3.0）にあります。

## 共通の決まり

* M88gnの**Tools→API server...**でオンにします（既定はオフ）。待ち受けるのは`127.0.0.1`だけで、ポートは既定18801です。
* すべてのパスは`/v1`の下です（例：`http://127.0.0.1:18801/v1/state`）。
* 本文と答えはJSONです（画像・メモリ・イメージのファイルは除く）。
* M88gnでトークンを設定したときは、すべての要求にヘッダー`X-Api-Token: トークン`が要ります。
* 数はJSONの数で返します。要求の番地などの数は、`"0xC000"`のような16進の文字列でも受け付けます。クエリの数は10進か`0x`の16進です。
* `cpu`は`main`（既定）か`sub`（サブシステムのCPU）です。
* 誤りは、HTTPのステータスと`{"error":{"code":"...","message":"..."}}`で返します。`code`で判断してください（`message`は人向けの説明です）。
* 止まっている間の要求も、その場で処理します。動いている間に読んだ値は、その時点の直近の状態です。

## 一覧

| メソッド | パス | 内容 |
| --- | --- | --- |
| GET | `/info` | 版・機種のモード・使える機能 |
| GET | `/openapi.yaml` | api.yaml |
| GET | `/state` | 今の状態 |
| POST | `/run` | 動かす（フレーム数を指定すれば、進めて止める） |
| POST | `/pause` | 止める |
| POST | `/reset` | リセット・電源の入れ直し |
| GET / POST | `/speed` | 速さ |
| GET / POST / DELETE | `/keys` | キーを押す・離す |
| GET / PUT | `/registers` | レジスター |
| GET / PUT | `/memory` | メモリ |
| GET | `/memory/find` | メモリを探す |
| GET | `/disasm` | 逆アセンブル |
| GET | `/text` | テキスト画面 |
| GET | `/screenshot` | 画面のPNG |
| GET | `/video` | パレット・画面の設定 |
| GET | `/drives` | ドライブ |
| POST | `/drives/{n}/mount` | ディスクを入れる |
| POST | `/drives/{n}/eject` | ディスクを取り出す |
| GET | `/drives/{n}/image` | ディスクのイメージを取り出す |
| GET | `/tape` | テープ |
| POST | `/tape/mount` | テープを入れる |
| POST | `/tape/eject` | テープを取り出す |
| GET | `/tape/image` | テープのファイルを取り出す |
| GET / POST | `/breakpoints` | ブレークポイント |
| GET / PATCH / DELETE | `/breakpoints/{id}` | 1つのブレークポイント |
| POST | `/step` `/step-over` `/step-out` `/run-to` | ステップ |
| GET / POST / DELETE | `/events` | イベントの記録 |
| GET | `/events/stream` | イベントをつないだまま受け取る（SSE） |
| GET | `/labels` | ラベルの一覧 |
| GET / PUT / DELETE | `/labels/{name}` | 1つのラベル |
| GET / POST / DELETE | `/trace` | 実行した命令の記録 |
| GET / POST / DELETE | `/sublog` | サブシステムとの通信の記録 |
| GET / POST | `/watches` | ウォッチ |
| GET / PATCH / DELETE | `/watches/{id}` | 1つのウォッチ |

## 情報

### GET /info

```json
{
  "api_version": "1.0",
  "app": { "name": "M88gn", "version": "1.7.0" },
  "machine_mode": "V2",
  "screen": { "width": 640, "height": 400 },
  "features": ["state", "control", "speed", "keys", "..."],
  "breakpoint_spaces": ["cpu", "ram", "n88rom", "..."],
  "spaces": ["cpu", "ram", "n88rom", "..."],
  "cpus": ["main", "sub"],
  "key_names": ["A", "B", "..."]
}
```

* `machine_mode`：`V1S`・`V1H`・`V2`・`N`（N-BASIC）・`N80`（PC-8001mkII）・`N80V2`（PC-8001mkII SR）・`V2CD`
* `spaces`：/memoryで使えるメモリの種類。`breakpoint_spaces`：ブレークポイント・ラベル・ウォッチで指定できるもの

### GET /openapi.yaml

api.yamlを返します（`servers`のポートは、そのときの設定）。

## 状態と実行

### 状態のオブジェクト

/state・/run・/pause・/reset・ステップの答えは、この形です。

```json
{
  "status": "paused",
  "reason": "breakpoint",
  "frame": 1234,
  "cycles": 4880000,
  "pc": { "main": 53260, "sub": 204 },
  "last_break": { "id": "b1", "cpu": "main", "access": "exec", "addr": 53260, "pc": 53260,
                  "space": "ram", "cycle": 4880000, "cycles_since_last_break": 27 },
  "drives": [ { "index": 0, "mounted": false }, { "index": 1, "mounted": false } ],
  "tape": { "mounted": false }
}
```

| 欄 | 内容 |
| --- | --- |
| `status` | `running`か`paused` |
| `reason` | 止まった理由（動いている間は`null`）。`breakpoint`・`step`・`manual`・`frame`。知らない値は「止まっている」の一種として扱う |
| `frame` | リセット（電源の入れ直しを含む）からのフレーム数 |
| `cycles` | リセットからのメインCPUのクロック数（メモリのウェイト込み） |
| `pc` | メイン・サブのPC |
| `last_break` | 直近に止まったときの情報（下の表。リセットで`null`） |
| `drives`・`tape` | /drives・/tapeと同じもの |
| `timed_out` | ステップの答えだけにある。止まらずに時間切れで返したら`true` |

`last_break`：

| 欄 | 内容 |
| --- | --- |
| `id` | 止めたブレークポイント（ブレークポイントで止まったときだけ） |
| `cpu` | `main`か`sub` |
| `access` | `exec`・`read`・`write`・`in`・`out`・`pattern`・`step`・`frame`・`manual` |
| `addr` | 実行・読み書きした番地（I/Oはポート、パターンは揃った所の先頭） |
| `space` | 実行・読み書きしたメモリ（`ram`・`gvram1`など、ALUを通したものは`alu`）。メインCPUのメモリのときだけ |
| `value` | 読み書きした値（実行・INと、ROMから読んだときは無い） |
| `pc` | その命令の番地 |
| `cycle` | 止まったときのクロック数 |
| `cycles_since_last_break` | 前に止まってからのクロック数 |

### GET /state

今の状態を返します。

### POST /run

| 本文 | 内容 |
| --- | --- |
| `{}` | 動かしてすぐ返す（動いていても誤りにしない） |
| `{"frames": N}` | Nフレーム（1〜3600）進めて止め（`reason: frame`）、止まった後の状態を返す。途中でブレークポイントに当たれば、そこで止めて返す |

### POST /pause

次のフレームの境目で止めます（`reason: manual`）。止まっていれば何もしません。

### POST /reset

| 本文 | 内容 |
| --- | --- |
| `{}` | ふつうのリセット（メモリは残る） |
| `{"hard": true}` | 電源の入れ直し（メインRAM・GVRAM・高速テキストVRAM・拡張RAM・サブシステムのRAM・ADPCMのRAMを起動したときの値にしてからリセット） |

* 止まっている間にリセットすると、リセットの後も止まったままです。
* /keysで押したままのキーは離します。`frame`と`cycles`は0に戻ります。

### GET / POST /speed

答え：`{"mode": "normal", "multiplier": 1.0}`

POSTの本文は`mode`か`multiplier`のどちらか（両方あれば`multiplier`）です。M88gnのメニューで変えたのと同じ扱いで、M88.iniに残ります。

| 値 | 内容 |
| --- | --- |
| `"mode": "normal"` | 等速 |
| `"mode": "fast"` | Burst mode（エミュレーターの中の時間を速く進める。CPUの速さは正しいまま） |
| `"mode": "unlimited"` | 全力駆動（CPUをできるだけ速く動かす。中の時間の進み方は正しくない） |
| `"multiplier": 2.0` | 等速に対する倍率（0.1〜10）。答えの`mode`は`multiplier` |

## キー

### POST /keys

```json
{ "events": [
  { "action": "down", "key": "SHIFT" },
  { "action": "tap",  "key": "H" },
  { "action": "up",   "key": "SHIFT" },
  { "action": "tap",  "key": "RETURN", "frames": 3 }
] }
```

`events`を並べた順に、フレームごとに進めます。

| `action` | 内容 |
| --- | --- |
| `down` | 押したままにする（`up`・`DELETE /keys`・リセットまで。要求をまたいで効く） |
| `up` | 離す |
| `tap` | `frames`（既定2、1〜3600）の間押して離す |

* キーは`key`（名前）か、`row`（0〜14、ポート00〜0E）と`bit`（0〜7）で指定します。
* `tap`の後は1フレーム空けます（同じキーを続けても別々に押した形になります）。
* `down`・`up`の直後の`tap`は、6フレーム待ってから押し始めます（SHIFTを別の要求で先に押す必要はありません）。
* 動いている間は、`tap`を進め終わってから返します。止まっている間はすぐ返し、残りは次に動かしたときに進みます。
* 途中に誤りがあれば、どのキーも押しません。
* 答えは押したままのキー：`{"held": [{"key": "SHIFT"}, {"row": 6, "bit": 3}]}`

キーの名前（大文字・小文字を区別しない）：

`A`〜`Z`、`0`〜`9`、`RETURN`、`ESC`、`SPACE`、`SHIFT`、`RSHIFT`、`CTRL`、`GRPH`、`KANA`、`CAPS`、`UP`、`DOWN`、`LEFT`、`RIGHT`、`F1`〜`F10`、`STOP`、`COPY`、`TAB`、`BS`、`INS`、`DEL`、`HOME`、`HELP`、`ROLLUP`、`ROLLDOWN`、`PC`、`ZENKAKU`、`KETTEI`、`HENKAN`、`@`、`[`、`YEN`、`]`、`^`、`-`、`:`、`;`、`,`、`.`、`/`、`_`、`NUM0`〜`NUM9`、`NUM*`、`NUM+`、`NUM=`、`NUM,`、`NUM.`、`NUM-`、`NUM/`、`NUMRETURN`

* 別名：`カナ`・`かな`（KANA）、`ENTER`（RETURN）、`CLR`（HOME）、`\`・`¥`（YEN）
* `F6`〜`F10`はSHIFTも押します。

### GET /keys

押したままのキーを、POSTの答えと同じ形で返します。

### DELETE /keys

全部離し、まだ進めていないものも捨てます。答えは`{"held": []}`です。

## メモリとCPU

### space（メモリの種類）

| space | 番地 | 内容 |
| --- | --- | --- |
| `cpu` | 0000〜FFFF | CPUから今見えているもの（`cpu=sub`ならサブCPUのROMとRAM） |
| `ram` | 0000〜FFFF | メインRAM |
| `n88rom`・`nrom`・`n80rom`・`n80srrom` | 0000〜7FFF | N88-BASIC・N-BASIC・N80・N80SRのROM |
| `n88e0`〜`n88e3`・`n80sr1` | 6000〜7FFF | N88-BASICの拡張ROM・N80SRの2つ目のROM |
| `eram0`〜`eram3` | 0000〜7FFF | 拡張RAM |
| `gvram0`〜`gvram2` | C000〜FFFF | GVRAM。N80モードは8000〜BFFF（PC-8001mkIIは`gvram0`だけ） |
| `tvram` | F000〜FFFF | 高速テキストVRAM |
| `textvram` | 0から | テキスト画面の行バッファ（DMAで読む所）の頭からの位置。1行は文字の後に属性の組（桁, 値） |
| `subram` | 4000〜7FFF | サブシステムのRAM |
| `subrom` | 0000〜1FFF | サブシステムのROM |

読んでもエミュレーションの状態は変わりません（`space=cpu`でALUのモードのGVRAMの窓を読んでも、ALUの比較データは変わりません）。

**ROMの中身は読めません。** ROMのspace（`n88rom`・`nrom`・`n80rom`・`n80srrom`・`n88e0`〜`n88e3`・`n80sr1`・`subrom`）は`403 rom_protected`です。`space=cpu`でも、CPUがROMを見ている番地（メインCPUは今のバンクで決まる。サブCPUは0000〜3FFF）は読めません。ROMのspaceの名前は、ブレークポイント・ウォッチ・ラベルのバンクの指定には使えます。

### GET /memory

`/memory?space=ram&addr=0xC000&len=256&format=hex`

| クエリ | 内容 |
| --- | --- |
| `space` | 必須 |
| `addr` | 先頭の番地（既定0） |
| `len` | バイト数（1〜1048576）。必須 |
| `format` | `bin`（既定）か`hex` |
| `cpu` | `main`（既定）か`sub` |

* `bin`はバイトの並びを返します。ヘッダー`X-Cpu`・`X-Space`・`X-Addr`（先頭の番地、10進）が付きます。
* `hex`は`{"cpu":"main","space":"ram","addr":49152,"len":256,"hex":"00ff..."}`（空白なし・小文字）です。
* 領域の終わりを越える分は切り詰めます（`len`が実際に返したバイト数）。
* 範囲にROMが1バイトでも入っていれば`403 rom_protected`です。

### PUT /memory

止まっている間だけです（動いている間は`409 not_paused`）。

`/memory?space=ram&addr=0xD000`、本文はバイトの並び（`application/octet-stream`）か`{"hex": "55aa"}`（1〜65536バイト）です。

* `ram`・`eram0`〜`3`・`gvram0`〜`2`・`tvram`は、そのメモリに直に書きます。
* `space=cpu`は、CPUがその番地に書くときに書かれるメモリに書きます（ブレークポイントには掛かりません）。ALUのモードのGVRAMの窓は`409 alu_mode`です（`gvramN`で書いてください）。
* `subram`はサブシステムのRAM（4000〜7FFF）です。
* ROMと`textvram`は`400 read_only_space`です。
* 答え：`{"cpu":"main","space":"ram","addr":53248,"len":2}`

### GET /memory/find

`/memory/find?space=ram&text=microsoft&nocase=true`

| クエリ | 内容 |
| --- | --- |
| `space` | 必須 |
| `hex`か`text` | 探すもの（1〜64バイト）。`text`はShift_JISにして探す |
| `nocase` | `true`なら英字の大文字・小文字を区別しない（`text`のとき） |
| `from`・`to` | 探す範囲（既定はそのspaceの全部） |
| `max` | 返す数の上限（既定256、65536まで） |
| `cpu` | `main`（既定）か`sub` |

答え：`{"cpu":"main","space":"ram","hex":"6d6963...","matches":[49152],"truncated":false}`（`max`を超えたら`truncated: true`）

ROMのspaceは`403 rom_protected`です。`space=cpu`では、ROMが見えている番地にかかる所は探しません。

### GET /registers

`/registers?cpu=main`

```json
{ "cpu": "main", "af": 0, "bc": 0, "de": 0, "hl": 0,
  "af_shadow": 0, "bc_shadow": 0, "de_shadow": 0, "hl_shadow": 0,
  "ix": 0, "iy": 0, "sp": 0, "pc": 0, "i": 0, "r": 0,
  "iff1": false, "iff2": false, "im": 0, "halted": false }
```

### PUT /registers

止まっている間だけです。書きたい欄だけを渡します（例：`{"pc": 53248, "bc": 4660}`。`halted`は書けません）。答えは書いた後のレジスターです。

### GET /disasm

`/disasm?addr=0x0000&count=16&cpu=main`

* `addr`を省略すると今のPCから、`count`は1〜1024（既定16）です。
* 表記はM88gnのコードの窓と同じです。読み方は/memoryの`space=cpu`と同じ（状態を変えない）です。

```json
{ "cpu": "main", "addr": 0, "instructions": [
  { "addr": 0, "bytes": "f3", "text": "DI", "label": "RESET" },
  { "addr": 1, "bytes": "31a0e1", "text": "LD   SP,0E1A0H" }
] }
```

`label`は、その番地にラベルがあるときだけ付きます。

ROMの所は`{ "addr": 0, "rom": true }`の1つにまとめ（続くROMの番地は飛ばします）、`bytes`・`text`を出しません。

## 画面

### GET /text

`/text`か`/text?format=plain`

* `plain`：`{"cols":80,"rows":25,"text":"行を改行でつないだもの"}`
* `full`（既定）：行ごとに`text`（後ろの空白を落とした文字）と`cells`（桁ごとの文字と属性）を返します。

```json
{ "cols": 80, "rows": 25, "lines": [
  { "text": "Ok", "cells": [
    { "char": "O", "code": 79, "width": 1, "color": 7, "reverse": false, "blink": false,
      "semigraphic": false, "secret": false, "upperline": false, "underline": false } ] } ] }
```

* 文字はASCII（5Cは円記号）と半角カナを文字にし、セミグラフィックと絵の字は`null`です（`code`は0〜255）。
* `color`は0〜7（白黒の属性のモードでは7）です。
* 40桁の表示なら、表示される偶数の桁だけを返します。
* 属性の読み方はM88gnのVideoの窓のTextと同じです。

### GET /screenshot

画面をPNGで返します。

* 表示のフィルター（CRT風のフィルター・表示の型）は掛けず、パレットどおりの色です。
* いつも640x400です。200ラインの画面は、M88gnの「偶数ライン」の設定どおりに描きます。
* `?lines=native`なら、200ラインの画面を偶数の行だけの640x200に詰めます（400ラインの画面はそのまま）。
* ヘッダー：`X-Width`、`X-Height`、`X-Lines`（画面のモード、200か400）

### GET /video

パレットと画面の設定を返します（M88gnのVideoの窓のPaletteと同じ情報）。

```json
{
  "graphics": { "lines": 200, "color": true, "width320": false, "display": true, "n80mode": false },
  "palette": [ { "r": 0, "g": 0, "b": 0 }, "... 8個" ],
  "background": { "r": 0, "g": 0, "b": 0 },
  "ports": { "30": 0, "31": 0, "32": 0, "53": 0 },
  "text": { "cols": 80, "crtc_cols": 80, "rows": 25, "width40": false, "lines_per_row": 16,
            "skip_line": false, "color_attributes": true, "attributes_per_row": 20,
            "bytes_per_row": 120, "base": 62408 }
}
```

* パレットの値はR・G・Bそれぞれ0〜7です。`ports`はポート30・31・32・53に書いた値です。
* `text.base`はテキストの行バッファの番地（DMA）です。

## ディスクとテープ

### GET /drives

`{"drives": [ドライブ, ドライブ]}`を返します。ドライブのオブジェクト：

| 欄 | 内容 |
| --- | --- |
| `index` | 0か1 |
| `mounted` | 入っているか |
| `source` | `path`（ホストのファイル）か`upload`（送ったイメージ） |
| `path` | `source: path`のとき |
| `name` | `source: upload`で名前を渡したとき |
| `image`・`image_count` | ファイルの中のイメージの番号（0から）と数 |
| `size`・`sha256` | ファイルの大きさとSHA-256（ゲストが書いた所をファイルに書いてから計る） |
| `writable` | 書き込めるか |

### POST /drives/{n}/mount

`n`は0か1です。2つの入れ方があります。

* JSON：`{"path": "C:\\games\\game.d88", "image": 0, "readonly": false}`でホストのファイルを開きます。
* バイナリ：`Content-Type: application/octet-stream`で、本文にイメージそのもの（.d88かFDX、16MBまで）を送ります。クエリ`image`（ファイルの中の番号）・`name`（表示用の名前）を付けられます。一時ファイル（`%TEMP%\M88gn_api`）に置いて開き、取り出すと消します。

答えは入れた後のドライブです。

### POST /drives/{n}/eject

取り出します。答えは`mounted: false`のドライブです。

### GET /drives/{n}/image

入っているイメージのファイル全体を返します（ヘッダー`X-Sha256`・`X-Image-Index`）。

* ゲストが書いた所をファイルに書いてから返します。
* ゲストが書き込みの途中なら、途中までの中身になります。確実に取るなら/pauseで止めてから取ってください。

### GET /tape

| 欄 | 内容 |
| --- | --- |
| `mounted` | 入っているか |
| `source`・`path`・`name` | ドライブと同じ |
| `size`・`sha256` | ファイルの大きさとSHA-256 |
| `position`・`length` | 今の位置と長さ（ミリ秒） |
| `playing`・`recording` | 再生中・録音中か |

### POST /tape/mount

ドライブと同じく、JSONの`{"path": "...", "readonly": false}`か、バイナリ（16MBまで、クエリ`name`）で入れます。

* 形式：頭が`PC-8801 Tape Image`ならT88、ほかは`name`の拡張子（.raw・.cmt）、無ければ.cmtです。.rawは読むだけです。
* M88gnのテープの窓で編集して保存していないときは、入れ替えません（`409 tape_modified`）。

### POST /tape/eject

取り出します。答えは`mounted: false`のテープです。

### GET /tape/image

テープのファイルの中身をそのまま返します（ヘッダー`X-Sha256`）。録音中のセーブ（モーターが止まったときにファイルに書く）と、テープの窓で編集して保存していないものは入っていません。

## デバッガ

### ブレークポイント

#### GET /breakpoints

`{"breakpoints": [ブレークポイント, ...]}`を返します。

#### POST /breakpoints

足したブレークポイントを`201`で返します。種類は3つです。

**メモリ**：`address`・`length`（既定1）と、`exec`・`read`・`write`のうち1つ以上。

```json
{ "address": "0xD00C", "exec": true }
{ "address": "0xC000", "length": 16000, "write": true, "space": "gvram1" }
```

* `space`が`cpu`（既定）なら、CPUがその番地を実行・読み書きすれば、どのバンクでも止まります。
* バンクの名前（/infoの`breakpoint_spaces`）を指定すると、そのバンクを実行・読み書きしたときだけ止まります。ALUを通した読み書きは、どの`gvramN`を指定していても止まります。
* サブCPUは`cpu`だけです。

**I/O**：`io: true`、`port`（0〜255）・`length`と、`read`（IN）・`write`（OUT）のうち1つ以上。

```json
{ "io": true, "port": "0x40", "read": true }
```

**パターン**：`pattern`と、探す範囲`address`・`length`。指定した並びが、CPUの書き込みで揃った瞬間に止まります（前から揃っていた所では止まりません）。

```json
{ "address": "0xC000", "length": 4096, "pattern": { "text": "GAME OVER" }, "space": "ram" }
```

* `pattern`は`bytes`（16進、1〜64バイト）か`text`（Shift_JISにして探す、1〜64バイト）です。`text`なら`nocase`も使えます。
* `space`は見るメモリで、`ram`（既定）・`eram0`〜`3`・`gvram0`〜`2`・`tvram`です。`tvram`は、高速テキストVRAMがF000〜FFFFに出ているとき（V1H・V2で、ポート32hのbit4が0）の書き込みでだけ止まります。

**共通の欄**：

| 欄 | 内容 |
| --- | --- |
| `cpu` | `main`（既定）か`sub` |
| `enabled` | 有効か（既定`true`） |
| `condition` | 条件式（63バイトまで。下の「条件式」）。成り立ったときだけ止まる |
| `hit_count` | 条件が成り立ったこの回数目から止める（0・1は毎回） |
| `comment` | コメント |

答えのブレークポイントには、足した欄に加えて`id`（例`b12`）と`hits`（条件が成り立った回数）が付きます。

* IDは消したものを使い回しません。
* M88gnでディスク・テープを入れ替えて、ディスクごとの設定の一覧に入れ替わると、新しいIDになります（イベント`breakpoints_replaced`）。読み込んだブレークポイントは、すべて無効（`enabled: false`）で入ります。
* M88gnの窓では同じ範囲のものを足すと1つにまとめますが、APIで足したものはまとめません。

#### GET / PATCH / DELETE /breakpoints/{id}

* GETは1つを返します。
* PATCHで変えられるのは`enabled`・`condition`・`hit_count`・`comment`だけです。変えると`hits`は0に戻ります。
* DELETEは`204`を返します。

#### 条件式

* 数は16進です（先頭は数字：`0C`・`1234`・`0FFH`・`0x1234`・`$1234`）。`#100`は10進です。
* レジスター：`A B C D E H L F I R AF BC DE HL IX IY SP PC IXH IXL IYH IYL AF' BC' DE' HL'`
* フラグ：`ZF CF SF PF`（`VF`）`HF NF`（0か1）
* `DATA`：読み書きした値（メモリの読み・書き、OUT。実行とINでは使えません）
* `ADDR`：アクセスした番地・ポート
* `[式]`：その番地の1バイト、`W[式]`：2バイト（CPUが今見ているメモリ）
* ラベル：`<名前>`か名前でその番地
* 文字：`'A'`でその文字の値（`'`は`'\''`と書きます）
* 演算子：`( ) ! ~ - * / % + - << >> < <= > >= == != & ^ | && ||`
* レジスターは命令の直前の値です。
* 例：`A==3`、`ZF && HL==0E000`、`[0E6CB]==0FF`、`DATA&80`、`[<BUF>]=='A'`

### ステップ

| パス | 内容 |
| --- | --- |
| `POST /step` | 命令を1つずつ進める（Step In）。`count`（1〜100000、既定1）回くり返す。`skip_interrupts`（`true`・`false`）を渡すと、このステップの間だけM88gnの「Skip Interrupts while Stepping」をその値にする |
| `POST /step-over` | CALL・RST・ブロック転送を飛ばして進める（Step Over）。ほかの命令ではStep Inと同じ |
| `POST /step-out` | 今のサブルーチンから戻るまで進める（Step Out）。スタックの先頭を戻り番地とみなす |
| `POST /run-to` | `address`に着くまで動かす（着いたときの`reason`は`step`）。動いている間でも使える |

```json
{ "cpu": "main", "count": 3, "timeout_ms": 10000 }
{ "address": "0xD020" }
```

* 止まるまで待って、止まった後の状態を返します。途中でブレークポイントに当たれば、そこで止まります。
* `timeout_ms`（0〜600000、既定10000）の間に止まらなければ、動いたままの状態（`status: running`、`timed_out: true`）を返します。その後は/stateかイベントで待ってください。キー待ちのループなど、なかなか戻らない所でStep Overや/step-outをすると起こります。
* /step・/step-over・/step-outは、止まっている間だけです（`409 not_paused`）。
* サブCPUが動いていない（ディスクを使っていない）ときは`409 cpu_idle`です。
* /step-outで戻り番地が見つからなければ`409 cannot_step_out`です。

### イベント

#### GET /events

`/events?since=e12`

```json
{ "enabled": true, "capacity": 1024, "cursor": "e14", "dropped": false, "events": [
  { "cursor": "e13", "type": "break", "cycle": 4880000, "frame": 1234, "reason": "breakpoint", "break": { "...": "last_breakと同じ" } },
  { "cursor": "e14", "type": "reset", "cycle": 0, "frame": 0, "hard": true }
] }
```

* `since`のカーソルより後のイベントを返します（省略は持っている中の一番古いものから）。答えの`cursor`を次の`since`に渡します。
* `dropped`は、カーソルより後のイベントを捨ててしまったか（持てる数を超えた）です。
* M88gnのメニューからの操作も記録します。

| `type` | 内容 |
| --- | --- |
| `break` | 止まった（`reason`と`break`） |
| `run` | 動かした |
| `reset` | リセット（`hard`） |
| `drive_mount`・`drive_eject` | ディスクを入れた・取り出した（`drive`） |
| `tape_mount`・`tape_eject` | テープを入れた・取り出した |
| `breakpoints_replaced` | ブレークポイント・ウォッチ・ラベルの一覧が入れ替わった |

知らない種類は読み飛ばしてください。

#### POST /events

記録は既定でオフです。`{"enabled": true, "capacity": 1024}`でオンにします（`capacity`は16〜100000）。答えは今の設定です（`events`は空、`cursor`は最新）。

#### DELETE /events

記録を消します。

#### GET /events/stream

Server-Sent Eventsで、新しいイベントを流します。

```
retry: 1000

id: e13
data: {"cursor":"e13","type":"break",...}

: keepalive
```

* つなぐと、イベントの記録をオンにします。
* `Last-Event-ID`ヘッダー（切れてつなぎ直したとき）かクエリ`since`があれば、その後から流します。どちらも無ければ、つないだ後のものだけです。
* 持てる数を超えて捨てたものがあれば`event: dropped`を送ります。
* 何も無い間は15秒ごとに`: keepalive`を送ります。

### ラベル

#### GET /labels

`{"labels": [{"name": "START", "cpu": "main", "space": "any", "address": 53248}, ...]}`

#### PUT /labels/{name}

```json
{ "cpu": "main", "space": "any", "address": "0xD000" }
```

* 名前がIDです（大文字・小文字を区別せずに重なりません）。同じ名前があれば移します。
* 名前は英字か`_ . ? @`で始め、英字・数字と`_ . ? @ $`だけです。レジスター・条件の名前（A・HL・NZなど）は使えません。使えない名前、ほかのラベルと重なる名前は`400 invalid_label`です。
* `space`は`any`（どのバンクでも。既定）か、バンクの名前（/infoの`breakpoint_spaces`の`cpu`以外）です。サブCPUは`any`だけです。
* 同じ所（CPU・番地・バンク）にほかの名前のラベルがあれば、置き換えます。
* 答えは付けたラベルです。

#### GET / DELETE /labels/{name}

GETは1つを返します。DELETEは`204`を返します。

### トレース

#### GET /trace

`/trace?count=100`

実行した命令を新しい順に返します。

```json
{ "enabled": true, "capacity": 1000, "count": 1000, "entries": [
  { "cpu": "main", "pc": 53260, "sp": 57760, "depth": 1, "text": "CALL 0D020H",
    "registers": { "af": 0, "bc": 0, "de": 0, "hl": 0, "ix": 0, "iy": 0, "sp": 57760 } } ] }
```

* `registers`は、その命令を実行する直前の値です。`depth`はCALL・RETから見た呼び出しの深さの目安です。
* `text`は今のメモリを逆アセンブルしたものです（記録したときと中身が違えば違います）。
* ROMの命令（今のバンクで決めます）は`"text": null, "rom": true`です。

#### POST /trace

`{"enabled": true, "capacity": 1000}`でオンにします（`capacity`は100〜1000。件数を変えると記録は消えます）。オンの間は少し遅くなります。M88gnのDebug→Trace Executionと同じです。

#### DELETE /trace

記録を消します。

### サブシステムとの通信の記録

#### GET /sublog

`/sublog?since=s120`

メインCPUとサブCPU（ディスク側）が8255のポートFC・FD（`handshake`ならFE・FFも）に書いた値を、古い順に返します。最近の4096件を持ちます。

```json
{ "enabled": true, "handshake": false, "cursor": "s121", "dropped": false, "entries": [
  { "cycle": 4880000, "from": "main", "port": 253, "value": 2, "pc": 14281 } ] }
```

* `from`は書いたCPUです（`main`ならメイン→サブ）。`pc`はOUTした命令の番地です。
* `since`に前の答えの`cursor`を渡すと、その後だけを返します。

#### POST /sublog

`{"enabled": true, "handshake": false}`でオンにします（既定はオフ）。オンの間は少し遅くなります。

#### DELETE /sublog

記録を消します（カーソルの番号は戻りません）。

### ウォッチ

値を眺める一覧です（止まりません。止めるには/breakpointsの`read`・`write`を使います）。M88gnのウォッチの窓と同じ一覧です。

#### GET /watches

`{"watches": [{"id": "w3", "cpu": "main", "space": "ram", "address": 53520, "size": 1, "label": "LIVES", "value": 3}, ...]}`

`value`は今の値です（2バイトならリトルエンディアン）。ROMのバンクのウォッチは`null`です。

#### POST /watches

```json
{ "cpu": "main", "space": "ram", "address": "0xD110", "size": 1, "label": "LIVES" }
```

* `space`は、メインCPUならバンクの名前（`ram`（既定）・`n88rom`・`gvram0`など。/infoの`breakpoint_spaces`の`cpu`以外）、サブCPUなら`cpu`（0000〜7FFF）です。
* 番地（`size`が2なら2バイトとも）がそのバンクに入らなければ`400 out_of_range`です。
* `label`は31バイトまでです。
* 足したウォッチを`201`で返します。

#### GET / PATCH / DELETE /watches/{id}

* GETは1つを返します。
* PATCHは渡した欄だけを変えます（CPUは変えられません）。
* DELETEは`204`を返します。
* ディスク・テープの入れ替えで一覧が入れ替わると、新しいIDになります（イベント`breakpoints_replaced`）。

## エラーコード

| ステータス | `code` | 内容 |
| --- | --- | --- |
| 400 | `bad_request` | JSONの誤り・必須の欄が無い・型が違う |
| 400 | `unknown_key` | 知らないキーの名前 |
| 400 | `unknown_space` | 知らないspace |
| 400 | `unsupported_space` | ブレークポイント・ラベルで使えないspace |
| 400 | `read_only_space` | 書けないspace |
| 400 | `out_of_range` | 範囲の外 |
| 400 | `invalid_image` | イメージが読めない |
| 400 | `invalid_label` | 使えない・重なるラベルの名前 |
| 401 | `unauthorized` | トークンが無い・違う |
| 403 | `rom_protected` | ROMの中身は読めない |
| 404 | `not_found` | 無いパス・ドライブの番号・ID |
| 404 | `file_not_found` | ホストのファイルが無い |
| 404 | `not_mounted` | ディスク・テープが入っていない |
| 405 | `method_not_allowed` | そのパスで使えないメソッド |
| 409 | `not_paused` | 止めてから行う操作 |
| 409 | `cpu_idle` | サブCPUが動いていない |
| 409 | `cannot_step_out` | 戻り番地が見つからない |
| 409 | `alu_mode` | ALUのモードのGVRAMの窓に`space=cpu`で書こうとした |
| 409 | `tape_modified` | テープの窓の編集を保存していない |
| 413 | `image_too_large` | イメージが16MBより大きい（本文全体は20MBまで） |
| 415 | `unsupported_media_type` | mountの本文がJSONでもバイナリでもない |
| 500 | `internal` | 指定のフレームまで進まないなど |
| 503 | `busy` | M88gnが30秒答えない |
