# CreateAnswer で SetLocalDescription に所有権を移した後の desc を参照して use-after-free になる

- Created: 2026-12-21
- Completed: {YYYY-MM-DD}
- Branch: feature/fix-session-description-create-answer-uaf
- Polished: 2026-12-21

## 目的

`src/session_description.cpp` の `SessionDescription::CreateAnswer()` で、`PeerConnectionInterface::SetLocalDescription()` に所有権を移譲した `SessionDescriptionInterface*` を成功コールバックへ渡しているため、同期失敗時に use-after-free が発生するのを防ぐ。

## 現状

`SessionDescription::CreateAnswer()` は `CreateAnswer` の成功コールバック内で、次の順に処理する (`src/session_description.cpp:92-111`):

```cpp
webrtc::scoped_refptr<webrtc::PeerConnectionInterface> rpc(pc);
auto with_set_local_desc = [rpc, on_success = std::move(on_success)](
                               webrtc::SessionDescriptionInterface* desc) {
  std::string sdp;
  desc->ToString(&sdp);
  RTC_LOG(LS_INFO) << "Created session description : " << sdp;
  rpc->SetLocalDescription(
      SetSessionDescriptionThunk::Create(nullptr, nullptr).get(), desc);
  if (on_success) {
    on_success(desc);
  }
};
rpc->CreateAnswer(CreateSessionDescriptionThunk::Create(
                      std::move(with_set_local_desc), std::move(on_failure))
                      .get(),
                  webrtc::PeerConnectionInterface::RTCOfferAnswerOptions());
```

`PeerConnectionInterface::SetLocalDescription(SetSessionDescriptionObserver*, SessionDescriptionInterface*)` は引数の `desc` の所有権を取り込む。libwebrtc m160 の `PeerConnection::SetLocalDescription()` は `desc` を `std::unique_ptr<SessionDescriptionInterface>` に包み、`CreateAnswer` のコールバックは signaling thread 上で実行されるため、`RunOnSignalingThread()` と operations chain が空の場合は `DoSetLocalDescription()` がその場で同期的に実行される。

`DoSetLocalDescription()` は `desc` を `std::unique_ptr` で受け取り、次のような失敗パスでは `desc` を PeerConnection に保持せずに返る:

- `session_error() != SessionError::kNone` の場合
- `ValidateSessionDescription()` が失敗した場合
- SDP munging が拒否された場合

これらのパスでは `DoSetLocalDescription()` の return 時点で `desc` が破棄され、その後 `SetLocalDescription()` が呼び出し元へ戻る。しかし `with_set_local_desc` は所有権を移譲した後の `desc` をそのまま `on_success(desc)` へ渡す。`on_success` に設定されている `SoraSignaling` のコールバックは `desc->ToString(&sdp)` を呼ぶ (`src/sora_signaling.cpp:1195-1207`、`1252-1265`、`1908-1922`) ため、解放済みオブジェクトの仮想関数・メンバを参照する use-after-free になる。

さらに、成功時も `desc` の所有者は PeerConnection 側へ移っており、呼び出し元が生存を前提にできる保証はない。`SetLocalDescription()` に渡すオブザーバは `SetSessionDescriptionThunk::Create(nullptr, nullptr)` なので、設定失敗時にもエラーが通知されず、上記のとおり `on_success` が無条件に呼ばれる構造になっている。

## 設計方針

所有権を移譲した後の生ポインタをコールバックへ渡さないようにする。

- `SetLocalDescription()` へ渡す前に `desc->ToString(&sdp)` で SDP 文字列を取得する、またはコールバック用に `desc->Clone()` した所有オブジェクトを用意する
- `SetLocalDescription()` には実際の成功・失敗を扱う `SetSessionDescriptionThunk` を渡し、成功時だけ `on_success`、失敗時は `on_failure` を呼ぶ
- コールバック用の `SessionDescriptionInterface` を渡す必要がある場合は、`std::unique_ptr` で所有権を保持し、コールバック実行中は生存していることを保証する。`on_success` の呼び出し後に破棄する
- 既存の公開コールバック型 `OnSessionCreateSuccessFunc` のシグネチャを維持するか、SDP 文字列を渡す形へ変更するかは API 互換性を確認して決める
- `pc == nullptr` の場合の防御もこの関数内で行う (別 issue の呼び出し側修正と合わせて二重防御とする)

## 完了条件

- `SetLocalDescription()` へ所有権を移譲した `desc` を、移譲後に参照しないこと
- `SetLocalDescription()` が同期的に失敗しても、`on_success` へ渡される `SessionDescriptionInterface` が有効なオブジェクトであること
- `SetLocalDescription()` の失敗時に `on_failure` が呼ばれ、設定できていない SDP を成功として後続処理へ流さないこと
- `CreateAnswer` の成功パスで従来どおり SDP が生成・送信されること
- AddressSanitizer を有効にしたビルドで、同期失敗を含む経路に use-after-free が検出されないこと
