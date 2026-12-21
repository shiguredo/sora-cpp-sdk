# CreatePeerConnection の失敗後に null の pc_ を SetOffer へ渡してクラッシュする

- Created: 2026-12-21
- Completed: {YYYY-MM-DD}
- Branch: feature/fix-signaling-peer-connection-null
- Polished: 2026-12-21

## 目的

`src/sora_signaling.cpp` の offer 処理で `CreatePeerConnection()` が `nullptr` を返した場合に、その戻り値を確認せず `SessionDescription::SetOffer()` へ渡しているため、null 参照でクラッシュするのを防ぐ。

## 現状

`SoraSignaling::OnRead` は offer 受信時に次の順で処理している (`src/sora_signaling.cpp:1074-1077`):

```cpp
pc_ = CreatePeerConnection(m.at("config"));

SessionDescription::SetOffer(
    pc_.get(), sdp,
    ...
```

`CreatePeerConnection()` (`src/sora_signaling.cpp:553-665`) は失敗時に `nullptr` を返す:

- `config_.proxy_url` が設定されていて `URLParts::Parse()` に失敗した場合 (`636-639` 行目)
- `config_.pc_factory->CreatePeerConnectionOrError()` が失敗した場合 (`655-662` 行目)

一方 `SessionDescription::SetOffer()` (`src/session_description.cpp:71-90`) は `pc` の null チェックを持たず、`session_description` の作成に成功すると 86 行目で `pc->SetRemoteDescription(...)` を呼ぶ。そのため `CreatePeerConnection()` が `nullptr` を返した場合は必ず null 参照になる。

再現条件は、`SoraSignalingConfig::network_manager` と `socket_factory` を設定したうえで `proxy_url` に不正な URL (例: `invalid`) を指定し、offer を受信することである。`CreatePeerConnection()` がエラーログを出して `nullptr` を返した直後に `SessionDescription::SetOffer()` が `pc->SetRemoteDescription()` を呼び、SIGSEGV でプロセスが落ちる。`CreatePeerConnectionOrError()` が失敗するケースでも同じ経路になる。

なお offer 分岐の後続処理 (`1193`、`1252` 行目など) や `SoraSignaling` の他の処理にも `pc_` を無検査で参照する箇所があるが、本 issue では最初に確実に到達する `SetOffer` 呼び出しを対象とする。

## 設計方針

`pc_ = CreatePeerConnection(...)` の直後で `pc_ == nullptr` を確認する。

- `pc_` が `nullptr` の場合は `SessionDescription::SetOffer()` を呼ばず、`OnRead` から戻る
- 接続状態に応じて既存の error 通知経路で切断理由を通知する。offer 受信時は WebSocket 接続済みの `State::Connected` なので、`SendOnDisconnect` に適切なエラーコードと `CreatePeerConnection` 失敗を表すメッセージを渡す
- `SessionDescription::SetOffer()` 側にも `pc == nullptr` の防御を追加する場合は、失敗コールバックを呼んで早期 return とする。ただし根本原因は呼び出し側で `CreatePeerConnection()` の戻り値を確認していないことにあるため、`SoraSignaling` 側のチェックを必須とする
- 正常な `pc_` が得られた場合の処理順・挙動は変更しない

## 完了条件

- `CreatePeerConnection()` が `nullptr` を返した場合に、`SessionDescription::SetOffer()` を呼ばず null 参照しないこと
- 不正な `proxy_url` を設定した `SoraSignaling` に offer が届いた場合、SIGSEGV せず `OnDisconnect` が 1 回通知されること
- `CreatePeerConnectionOrError()` が失敗する場合にも同じ防御が働くこと
- 正常な接続・offer 処理に回帰がないこと
