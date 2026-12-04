# SoraClientContext から worker_thread を削除する

- Created: 2026-09-15
- Completed: {YYYY-MM-DD}
- Reopened: 2026-12-04
- Branch: feature/remove-worker-thread
- Polished: 2026-12-04

## Reopen 理由

- webrtc-build が `PeerConnectionFactoryDependencies::worker_thread` と `PeerConnectionFactoryInterface::worker_thread()` の削除系 CL を含む m160.8195.0.0 をリリースした
- 専用 worker thread の生成をやめて network thread を使う対応 (方針1) は 0103 で完了しており、`src/sora_client_context.cpp` に専用 worker thread の生成は残っていない
- `include/sora/sora_client_context.h` の `SoraClientContext::worker_thread()` が network thread を返すだけの後方互換用アクセサとして残っているため、これを削除する作業を進める

## 目的

libwebrtc で worker thread が廃止されたことに合わせて、Sora C++ SDK の公開ヘッダに後方互換用として残していた `SoraClientContext::worker_thread()` を削除する。worker thread の概念を SDK の公開 API からなくし、network thread と signaling thread だけを公開する。

## 現状

- `include/sora/sora_client_context.h` の `SoraClientContext::worker_thread()` が、network thread を返すだけの後方互換用アクセサとして残っている
- `src/sora_client_context.cpp` の `SoraClientContext::Create` は network thread と signaling thread だけを生成しており、専用 worker thread は生成していない
- `src/sora_peer_connection_factory.cpp` の `CreateModularPeerConnectionFactoryWithContext()` は、`webrtc::PeerConnectionFactoryProxy::Create()` に `factory->network_thread()` を渡している
- `SoraClientContext::worker_thread()` は公開ヘッダにあるため、削除は利用側に対する後方互換のない変更になる
- sora-cpp-sdk の `src/` `include/` `test/` `examples/` に `SoraClientContext::worker_thread()` の呼び出しは無い

## 設計方針

- `include/sora/sora_client_context.h` から `SoraClientContext::worker_thread()` アクセサと、その説明コメントを削除する
- 後方互換のない変更のため、`CHANGES.md` の `## develop` に `[CHANGE]` を記載する
- `src/sora_peer_connection_factory.cpp` のセカンダリスレッドの指定は 0121 で m160 対応として行うため、本 issue では変更しない
- 0121 の m160 対応が完了した状態を前提とし、0121 の後に着手する
- 下流 SDK の追随はこのリポジトリの対象外とする。sora-unity-sdk は `src/sora.cpp` で `sora_context_->worker_thread()` を呼んでおり、sora-unity-sdk の 0093 で追随する

## 完了条件

- `git grep -n worker_thread -- src include test examples` が 0 件になっていること
- `python3 run.py build ubuntu-26.04_x86_64 --test` が成功すること (CUDA が無い環境では `--disable-cuda` を付ける)
- `_build/ubuntu-26.04_x86_64/release/test/` 配下の `base_renderer` / `video_factory_data_race` / `video_factory_env` / `sora_client_context` / `audio_device` を直接実行して成功すること
- `CHANGES.md` の `## develop` に `[CHANGE]` が記載されていること
- GitHub Actions の build-windows / build-macos / build-ubuntu と、e2e-test の GitHub-hosted ランナーのジョブが成功すること
  - self-hosted ランナーの HWA / device / Raspberry Pi ジョブは実機依存のため対象外とする
