# libwebrtc のバージョンを m160.8195.0.0 に上げる

- Created: 2026-12-04
- Completed: 2026-12-04
- Branch: feature/update-m160.8195.0.1
- Polished: 2026-12-04

## 目的

webrtc-build が m160.8195.0.0 をリリースしたため、Sora C++ SDK が利用する libwebrtc を m159.8154.0.0 から m160.8195.0.0 に更新する。m160 では `webrtc::PeerConnectionFactory::worker_thread()` が削除されており、現状のソースではビルドできないため、削除された API への参照も合わせて取り除く。

## 現状

- `DEPS` と `examples/DEPS` の `WEBRTC_BUILD_VERSION` は `m159.8154.0.0`
- `src/sora_peer_connection_factory.cpp` の `CreateModularPeerConnectionFactoryWithContext()` は、`webrtc::PeerConnectionFactoryProxy::Create()` のセカンダリスレッドに `factory->worker_thread()` を渡している
- m160 の `webrtc::PeerConnectionFactory` は `worker_thread()` を持たず、代わりに `network_thread()` を公開している

## 設計方針

- `DEPS` と `examples/DEPS` の `WEBRTC_BUILD_VERSION` を `m160.8195.0.0` に更新する
- `webrtc::PeerConnectionFactoryProxy::Create()` のセカンダリスレッドには `factory->network_thread()` を渡す
  - この置き換えは m160 でのビルドに必須なため本 issue で行う。公開ヘッダの `SoraClientContext::worker_thread()` の削除は 0104 で扱う
- `CHANGES.md` の `## develop` に libwebrtc と Examples の更新エントリを追加する

## 完了条件

- `python3 run.py build ubuntu-26.04_x86_64 --test` が成功すること (CUDA が無い環境では `--disable-cuda` を付ける)
- `_build/ubuntu-26.04_x86_64/release/test/` 配下の `base_renderer` / `video_factory_data_race` / `video_factory_env` / `sora_client_context` / `audio_device` を直接実行して成功すること (`e2e` と `audio_adaptive_ptime` は Sora サーバーが必要なため CI で確認する)
- `python3 examples/sumomo/run.py build ubuntu-26.04_x86_64 --local-sora-cpp-sdk-dir .` が成功すること (CUDA が無い環境では `--local-sora-cpp-sdk-args="--disable-cuda"` を付ける)
- `CHANGES.md` の `## develop` に libwebrtc と Examples の更新エントリが追加されていること
- GitHub Actions の build-windows / build-macos / build-ubuntu (Windows / macOS / iOS / Android / Ubuntu) と、e2e-test の GitHub-hosted ランナーのジョブが成功すること
  - self-hosted ランナーの HWA / device / Raspberry Pi ジョブは実機依存のため対象外とする
  - iOS / Android はビルドが通ることまでを確認し、実機での動作確認は行わない

## 解決方法

- `DEPS` と `examples/DEPS` の `WEBRTC_BUILD_VERSION` を `m160.8195.0.0` に更新する
- `src/sora_peer_connection_factory.cpp` の `CreateModularPeerConnectionFactoryWithContext()` で、`webrtc::PeerConnectionFactoryProxy::Create()` のセカンダリスレッドに `factory->network_thread()` を渡すように変更する。m160 で `webrtc::PeerConnectionFactory::worker_thread()` が削除されたため
- `CHANGES.md` の `## develop` に libwebrtc と Examples の更新エントリを追加する
- macOS と iOS のリンクにシステムの libc++abi を追加する。Apple 向けの libwebrtc のアーカイブに libc++abi が含まれないため
- formatter ワークフローのキャッシュを、`DEPS` と `VERSION` が一致するキーの完全一致でのみ復元するようにする。libwebrtc の libc++ 更新時に古い依存ライブラリが復元されるのを防ぐ
- テストの追加は無い。既存の `base_renderer` / `video_factory_data_race` / `video_factory_env` / `sora_client_context` / `audio_device` が成功することを確認した
