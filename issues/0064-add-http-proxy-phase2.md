# HTTP Proxy 対応 Phase 2（OS 設定の自動参照）

- Created: 2026-09-10
- Completed: {YYYY-MM-DD}
- Branch: feature/add-http-proxy-phase2
- Polished: 2026-11-30

## 目的

Sora C++ SDK のプロキシ設定が未指定の場合に OS のプロキシ設定を自動参照し、手動設定なしでプロキシ経由の接続を可能にする。企業ネットワーク環境での設定コストを削減する。

## 現状

Phase 1 でプロキシを手動指定できるようになっているが、OS のプロキシ設定は参照していない。

- `include/sora/sora_signaling.h` の `SoraSignalingConfig` が `proxy_url` / `proxy_username` / `proxy_password` / `proxy_agent` を持つ。`network_manager` と `socket_factory` は TURN へのプロキシ適用時に必須で、WebSocket (wss) のプロキシ接続だけなら不要
- `src/sora_signaling.cpp` の `SoraSignaling::DoConnect` と `SoraSignaling::Redirect` は `proxy_url` が空でなければ `Websocket::https_proxy_tag` のコンストラクタを使い、WebSocket (wss) を HTTPS プロキシの CONNECT 経由にする
- `src/sora_signaling.cpp` の `SoraSignaling::CreatePeerConnection` は `proxy_url` が空でなく、かつ `network_manager` と `socket_factory` が設定されている場合に `webrtc::BasicPortAllocator::set_proxy` を呼び、TURN-TCP をプロキシ経由にする
- `examples/sumomo/src/sumomo.cpp` は `--proxy-url` / `--proxy-username` / `--proxy-password` で手動設定し、`SoraClientContext` から `default_network_manager()` / `default_socket_factory()` を取得して `SoraSignalingConfig` に設定する
- `proxy_url` が空の場合はプロキシなしで接続する
- 環境変数や OS のプロキシ設定を読むコードは存在しない

## 設計方針

- `proxy_url` が空の場合に OS のプロキシ設定を読む経路を追加する。読み取り方法はプラットフォームで異なるため、調査したうえで実装する
  - Windows: `WinHttpGetIEProxyConfigForCurrentUser` / `WinHttpGetProxyForUrl`
  - macOS: `CFNetworkCopySystemProxySettings` または `SCDynamicStoreCopyProxies`
  - Linux: 環境変数 `http_proxy` / `https_proxy` / `all_proxy` / `no_proxy`（それぞれ大文字版も含む）
- 対象プラットフォームは Windows / macOS / Linux とする。iOS / Android では OS のプロキシ設定を参照せず従来どおり（プロキシなし）で接続し、対応が必要になった場合は別 issue で検討する
- OS 設定の読み取りは `SoraSignaling` の内部で行い、利用者に追加の API 呼び出しを要求しない。読み取り結果（プロキシ URL、認証情報、バイパス一覧）は `SoraSignaling` の内部状態に保持する
- 読み取った OS 設定は `proxy_url`（認証情報があれば `proxy_username` / `proxy_password`）へ正規化し、明示設定と同じ適用経路（`SoraSignaling::DoConnect` / `Redirect` / `CreatePeerConnection`）に載せる。プロキシ接続の経路は新たに追加しない
  - `proxy_url` は Phase 1 と同じ `http://host:port` 形式にする。`Websocket::ConnectProxy` は `http` スキームのみを受け付けるため、OS 設定の `host:port` をそのまま設定しない
  - Linux の環境変数 URL に含まれる `user:pass@` は `proxy_username` / `proxy_password` へ分離する（URL エンコードされている場合はデコードする）。Windows / macOS の OS 設定 API からは認証情報を取得できないため、認証なしのプロキシとして扱う
- プロキシの選択は HTTPS プロキシ設定、HTTP プロキシ設定、`all_proxy` の順に、HTTP プロキシとして使えるものを選ぶ。SOCKS5 しか有効なプロキシがない場合はプロキシなしとする
- OS 設定のバイパス指定（Linux の `no_proxy`、Windows のプロキシバイパス、macOS の ExceptionsList）を読み取り、一致するホストへの接続はプロキシなしとする。照合は各プラットフォームのバイパス指定の書式に従う（Linux の `no_proxy` はカンマ区切りのホスト名・ドメイン・IP アドレス・CIDR を対象にする）
  - バイパス判定は SDK 側で行う。libwebrtc の `ProxyInfo` には `bypass_list` があるが、libwebrtc の TCP ソケット実装は `PROXY_HTTPS` のとき `AsyncHttpsProxySocket` を使うだけで `bypass_list` を参照しないため、`pi.bypass_list` に設定しても効かない
  - WebSocket はシグナリング URL のホストで判定する。TURN-TCP は `jconfig` の `iceServers` に含まれる TURN URL のホストで判定する
  - TURN-TCP は `BasicPortAllocator` が 1 つのプロキシ設定しか持てないため、複数の TURN URL があり一部だけがバイパス対象の場合は、プロキシを適用する TURN-TCP の URL が 1 つでもあればすべての TURN-TCP にプロキシを適用する（バイパス対象の TURN-TCP もプロキシ経由になる）
- 明示設定（`proxy_url` 非空）を優先し、未指定時のみ OS 設定にフォールバックする。明示設定時は OS 設定を読まないため、OS のバイパス指定も適用しない
- libwebrtc の `ProxyInfo`（`webrtc::revive::ProxyType`）で TURN に適用できるのは `PROXY_HTTPS` のみで、SOCKS5 を使うには専用のソケット実装が必要になる。SOCKS5 しか有効なプロキシがない場合は本 issue のスコープ外とし、プロキシなしで接続して警告ログを出力する。SOCKS5 対応が必要になった場合は別 issue で検討する
- PAC ファイルの自動解決は本 issue のスコープ外とし、別 issue とする。Windows の `WinHttpGetProxyForUrl` や macOS の CFNetwork の PAC API を使えば OS 側で解決できるが、プラットフォームごとの実装差が大きいため、本 issue では静的なプロキシ設定の取得を必須とし、PAC の自動解決は必須としない
- `network_manager` / `socket_factory` の設定は Phase 1 と同じく利用側の責務とする（SDK 側に `SoraClientContext` から取得するヘルパーは追加しない）。未設定の場合、OS 設定の自動参照で `proxy_url` が決まっても TURN へのプロキシ適用はスキップし、WebSocket (wss) のみプロキシ経由で接続して警告ログを出力する

## 完了条件

- Windows / macOS / Linux のそれぞれで、`proxy_url` 未指定でも、OS のプロキシ設定が HTTP プロキシを指す環境（SOCKS5 しか有効でない場合は対象外）で、WebSocket (wss) と TURN-TCP がプロキシ経由で接続できること。TURN-TCP の確認は `network_manager` / `socket_factory` を設定した利用側（例: sumomo）で行う
- `proxy_url` を指定した場合は従来どおり明示設定が優先され、Phase 1 の挙動が変わらないこと
- プロキシ設定がない環境、または SOCKS5 しか有効なプロキシがない環境では、従来どおりプロキシなしで接続できること
- OS 設定のバイパス指定に一致するホストへはプロキシなしで接続できること。WebSocket はシグナリング URL のホスト、TURN-TCP は TURN URL のホストで判定する（複数の TURN URL があり一部だけがバイパス対象の場合の扱いは設計方針のとおり）
- `CHANGES.md` の `## develop` に `[ADD]` エントリを追記すること
