# iPhone 3G（iPhone1,2 / N82AP）・iOS 4.2.1（8C148）脱獄ガイド（Windows 11）

- 調査日: 2026-12-11（この日時点の情報）
- 範囲: 公開資料の確認と、HTTP の HEAD / GET による到達確認のみ。**端末には何も送っていない。脱獄・インストールは未実施**。手順は未検証。
- 表記: [確認]＝一次資料または実測で確認 / [報告]＝掲示板・コメント等の報告 / [推定]＝推論 / [未確認]＝確かめられなかった

## 改訂（オーケストレーター、2026-12-11）— 詰まっていた 2 点の解決

1. **redsn0w の入手先**: iPhone Dev Team の配布物のアーカイブ <https://iphone-dev.com/downloads> に、
   Windows 版の `redsn0w_win_0.9.6rc19.zip`（2011-07、13,643 KB）などがそろっている。0.9.6rc 系は iOS 4.2.1 の iPhone 3G に対応している版。
   ただし、このサイトは「Dev Team とは無関係のアーカイブ」と明記している。**実行前に VirusTotal などで検査すること。**
   Windows 11 では、互換モード（Windows 7）と「管理者として実行」を使う。
2. **AppSync は不要**: 脱獄した端末では、Cydia のアプリと同じように、`.app` を `/Applications/` に置き、
   `uicache`（パッケージ `uikittools`）でホーム画面に登録すれば起動できる。署名は ldid の疑似署名で足りる。
   この方式を採用し、`tools/dev.py` が AFC2 で配置して、USB 経由の SSH で `uicache` を実行する。
   saurik のリポジトリ（`http://apt.saurik.com/`、HTTP のため iOS 4 でも届く）の索引で、次の 3 つが iOS 4 で使える条件になっていることを確認した。
   - `uikittools` 1.1.12（firmware < 8.3）
   - `openssh` 6.7p1-13
   - `com.saurik.afc2d` 1.2（firmware < 8.0）

**Cydia で入れるもの**: OpenSSH、Apple File Conduit "2"、UIKit Tools（入っていなければ）。AppSync は入れなくてよい。

## 結論（調査時点。上の改訂を優先）

- 脱獄ツールは **redsn0w（Windows 版）**。greenpois0n は iPhone 3G 非対応 [確認]。Legacy iOS Kit は Linux/macOS 専用で Windows では使えない [確認]。
- **詰まっている点は 2 つ**
  1. **iOS 4.2.1 用 AppSync の入手先が見つからない。** 元の配布元 `cydia.hackulo.us` は DNS 解決に失敗した [確認]。
  2. **redsn0w 0.9.6b4 の Windows 版の信頼できる入手先が見つからない** [確認]。

## 手順（脱獄 → Cydia → OpenSSH・AFC2）

1. **IPSW を用意**（復元はしない。redsn0w が参照用に読む）。`iPhone1,2_4.2.1_8C148_Restore.ipsw`（323 MiB）。入手元は https://ipsw.me/download/iPhone1,2/8C148/ 。PowerShell で照合: `Get-FileHash ".\iPhone1,2_4.2.1_8C148_Restore.ipsw" -Algorithm SHA1` の結果が `d2ed58586e8ca2153f2e2ec585bba8afc5173378` と一致すること [確認]。
2. **端末と PC を確認**: 設定 → 一般 → 情報で「4.2.1（8C148）」。iTunes で端末が認識されること。バックアップを取る。充電器を繋いで作業 [報告]。
3. **redsn0w を管理者として実行**（iClarified は Vista/7 向けに管理者実行を案内）。iClarified の手順にある「復元」は不要（既に 4.2.1）[確認]。
4. redsn0w で IPSW を指定 → 次へ。オプション:
   - **Cydia: オン** [確認]
   - **Install iPad Baseband: 必ずオフ**（06.15 に変わり、純正 4.2.1 への復元もできなくなる）[確認]
   - Enable multitasking: オフ推奨（iClarified によると 3G が非常に遅くなる）[確認]
5. **DFU モード**（ボタンは本人が操作）: 電源を切って USB 接続 → 電源とホームを 10 秒 → 電源を離し、redsn0w が検出するまでホームを押し続ける [確認]。
6. redsn0w が ramdisk と kernel を送るのを待つ → 完了 → 端末が約 5 分で再起動 → Cydia が出れば成功 [確認]。
7. **Cydia でソース追加**: Manage → Sources → Edit → Add → `http://apt.saurik.com/`（HTTP）。**OpenSSH**（Networking）と「Apple File Conduit "2"」（afc2d 1.2、System）を入れる [確認]。
8. OpenSSH の初期パスワードは `alpine`（root / mobile）。ログイン後すぐ `passwd` で変更 [確認・一部報告]。
9. **AppSync（AppSync for OS 4.2）**: 入手先が見つかるまで保留。見つかれば Cydia の Sources に追加して導入。

## Cydia が使えない場合（.deb を手動で入れる）

- AutoInstall は `/var/root/Media/Cydia/AutoInstall`。ここに .deb を置き、再起動を 2 回すると入る [報告・iDownloadBlog の手順]。
- 標準 AFC（iTunes・iFunBox 経由）は `/private/var/mobile/Media` に閉じている [確認]。`/var/root` には届かない。
- `/var/root` に届かせるには **AFC2**（ルート全体の公開）か **SSH** が要る [確認]。どちらを入れるにも Cydia か手動の .deb が必要。**これが鶏と卵**。
- 抜け道: **Cydia から apt.saurik.com の afc2d と OpenSSH を入れる**。AutoInstall は要らなくなる。今回の確認で、4.2.1 を含む指定の .deb が索引にあり到達できたのはここだけ [確認]。
- SSH の代わりに、端末内で打てる Mobile Terminal も apt.saurik.com にある（索引では "Obsolete"）。4.2.1 での動作は未確認 [確認・未確認]。
- どこからも入らない場合の抜け道は未確認。
- PodTube の IPA 転送だけなら AFC2 は不要の可能性が高い。標準 AFC で `/var/mobile/Media` に置き、installation_proxy で入れる構成が考えられる [推定・未検証]（`docs/PLAN.md` の計画と同じ方向）。

## 未確認・注意

- **AppSync（4.2.1 版）**: 入手先なし。`cydia.hackulo.us` は DNS 解決失敗 [確認]。SourceForge の AppSync は Unified で iOS 5 以降 [確認]。Legacy iOS Kit の wiki も「AppSync Unified は iOS 5 以降」と明記 [確認]。
- **redsn0w 0.9.6b4 の Windows 版**: 公式の配布先を確認できず。OSXDaily の記事にある非公式ミラーは 2 件とも到達不可（HTTP 522 と接続失敗）[確認]。入手する場合は配布元を自分で確かめ、検査してから実行する。
- **版の選び方**: 0.9.6b4（2010-11-23）は Apple Wiki で「iOS 4.1〜4.2.1 の対応機器を脱獄」と記載 [確認]。0.9.6b5 で「ベースバンド更新」機能が加わったので、ベースバンドに触れたくないなら b4 が安全側 [推定]。0.9.6rc8 で成功したとのコメントあり [報告]。0.9.8b7b は「4.1〜4.3.3 を untethered」と記載 [確認]、3G での検証は未確認。0.9.15b3（最終版）は iOS 6 系向けで 3G の 4.2.1 には不向き [確認・報告]。
- **untethered（再起動後も PC なしで脱獄が残る）**: iPhone 3G の bootrom 脆弱性は Pwnage 2.0（S5L8900）[確認]。24kpwn は 3GS と iPod touch 2G 向けで、3G の根拠ではない [確認]。b4 の記述から 3G は untethered と読めるが、資料で記述が食い違う [未確認]。再起動テストで確かめる。
- **Windows 11**: redsn0w は Windows 10 以降で USB 問題の報告あり [確認]。CPU を 1 コアに固定して固まりを回避した報告あり [報告]。Windows 11 での効果は未確認。libusb は redsn0w には不要と見られる [推定]。
- **アクティベーション**: 「ActivationState が hidden」の件は根拠を確認できず [未確認]。復元しない前提なら、再アクティベーションは要らない見込み [推定]。
- **TLS と時刻**: iOS 4.2.1 は TLS 1.0 のみ（`docs/PLAN.md` の記載）。HTTPS の Cydia ソースは失敗する見込み [推定]。HTTP のソースを使い、端末の日付と時刻は自動設定にする。
- **リポジトリ**: apt.saurik.com は HTTP で索引と .deb を配信 [確認]。afc2d 1.2 は `firmware (<< 8.0)` の指定 [確認] で 4.2.1 の範囲内。ただし実機での動作は未確認。OpenSSH の索引の既定版は 6.7p1-13（2016）[確認]。4.2.1 で動かなければ 5.8p1-9（2011-02）を探す [未確認]。ModMyi と ZodTTD/MacCiti は 2017 年に閉鎖 [確認]。BigBoss はトップが応答したが、iOS 4 用の索引は未確認 [未確認]。
- **AFC2 のリスク**: 端末の全ファイルを USB に公開する（saurik の説明）。作業後は削除を検討 [推定]。
- **既定パスワード**: `alpine` のまま運用しない [確認]。
- **ストレージ**: 必要な空き容量は未確認。余裕を持つ [未確認]。
- **r/LegacyJailbreak**: 取得できなかった（Reddit が本文を返さない）[未確認]。Legacy iOS Kit の wiki は「LegacyJailbreak Archives」を案内している。

## 実測ログ（2026-12-11）

| 対象 | 結果 |
|---|---|
| ipsw.me の iPhone 3G 4.2.1 ページ | 200。SHA1 `d2ed58586e8ca2153f2e2ec585bba8afc5173378`、323 MiB [確認] |
| Apple 直リンク（2010 年の iClarified 記事に掲載） | HEAD 200、Content-Length 338,579,762 バイト（323 MiB と一致）[確認] |
| apt.saurik.com（索引・.deb） | 索引 200。.deb は 302 → cache.saurik.com（HTTP）で 200 [確認] |
| cydia.hackulo.us | DNS 解決失敗（curl 終了コード 6）[確認] |
| redsn0w 0.9.6b4 Windows 版の非公式ミラー 2 件 | HTTP 522 と接続失敗（URL は記載しない）[確認] |
| apt.thebigboss.org | トップ応答。/repofiles/cydia/ は 403 [確認] |
| reddit r/LegacyJailbreak | 本文を取得できず [確認] |

## 出典

- Apple Wiki「redsn0w」（版の一覧、対応機器、Windows 10 の USB 問題、使われた exploit）: https://www.theapplewiki.com/wiki/Redsn0w
- Apple Wiki「greenpois0n (jailbreak)」（RC5 は 4.2.1 対応だが iPhone 3G は除外）: https://www.theapplewiki.com/wiki/Greenpois0n_(jailbreak)
- Apple Wiki「AFC」（標準 AFC の範囲と AFC2 の説明）: https://www.theapplewiki.com/wiki/AFC
- Apple Wiki「Pwnage 2.0」（検索要約のみで確認）: https://theapplewiki.com/wiki/Pwnage_2.0
- Legacy iOS Kit README（Linux/macOS 専用、iPhone 3G は 3.1〜4.2.1）: https://raw.githubusercontent.com/LukeZGD/Legacy-iOS-Kit/main/README.md
- Legacy iOS Kit wiki「App Management」（AppSync Unified は iOS 5 以降）: https://github.com/LukeZGD/Legacy-iOS-Kit/wiki/App-Management
- Legacy iOS Kit wiki「Jailbreaking」（ラムディスク方式は redsn0w と同じ）: https://github.com/LukeZGD/Legacy-iOS-Kit/wiki/Jailbreaking
- ipsw.me「iOS 4.2.1 (8C148) for iPhone 3G」: https://ipsw.me/download/iPhone1,2/8C148/
- iClarified「redsn0w で 4.2.1 を脱獄（Windows、2010-11-28、コメント含む）」: https://www.iclarified.com/12949/how-to-jailbreak-and-unlock-your-iphone-3g-using-redsn0w-windows-421
- iClarified「Cydia で OpenSSH を入れる（2009、root / alpine）」: https://www.iclarified.com/5637/how-to-install-openssh-on-your-iphone-cydia
- Redmond Pie「AppSync 4.2 for iOS 4.2.1」（2010-11-24、cydia.hackulo.us）: https://www.redmondpie.com/appsync-4.2-for-ios-4.2.1-devices-is-now-available-on-cydia/amp/
- OSXDaily「redsn0w 0.9.6b4」（2010-11-23）: https://osxdaily.com/2010/11/23/redsn0w-0-9-6b4-download/
- iDownloadBlog「.deb の手動導入（AutoInstall）」: https://www.idownloadblog.com/2011/06/16/manually-install-deb/
- saurik のリポジトリ: http://apt.saurik.com/ （iOS 索引: http://apt.saurik.com/dists/ios/main/binary-iphoneos-arm/Packages ）
- afc2d 1.2（saurik）: https://cydia.saurik.com/info/com.saurik.afc2d
- MacRumors「ModMyi / ZodTTD/MacCiti の閉鎖」（2017-11-23）: https://www.macrumors.com/2017/11/23/modmyi-macciti-cydia-repos-shut-down/
- SourceForge「AppSync」（Unified、iOS 5 以上）: https://sourceforge.net/projects/appsync.mirror/
- BigBoss（トップ）: http://apt.thebigboss.org/
- 本リポジトリの計画: `docs/PLAN.md`
