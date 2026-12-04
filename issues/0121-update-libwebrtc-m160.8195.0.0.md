# libwebrtc のバージョンを m160.8195.0.0 に上げる

- Created: 2026-12-04
- Completed: {YYYY-MM-DD}
- Branch: feature/update-m160.8195.0.0
- Polished: {YYYY-MM-DD}

## 目的

webrtc-build が m160.8195.0.0 をリリースしたため、Sora C++ SDK が利用する libwebrtc を m159.8154.0.0 から m160.8195.0.0 に更新する。m160 では `webrtc::PeerConnectionFactory::worker_thread()` が削除されており、現状のソースではビルドできないため、削除された API への参照も合わせて取り除く。

## 現状

- `DEPS` と `examples/DEPS` の `WEBRTC_BUILD_VERSION` は `m159.8154.0.0`
- `src/sora_peer_connection_factory.cpp` の `CreateModularPeerConnectionFactoryWithContext()` は、`webrtc::PeerConnectionFactoryProxy::Create()` のセカンダリスレッドに `factory->worker_thread()` を渡している
- m160 の `webrtc::PeerConnectionFactory` は `worker_thread()` を持たず、代わりに `network_thread()` を公開している

## 設計方針

- `DEPS` と `examples/DEPS` の `WEBRTC_BUILD_VERSION` を `m160.8195.0.0` に更新する
- `webrtc::PeerConnectionFactoryProxy::Create()` のセカンダリスレッドには `factory->network_thread()` を渡す
- `CHANGES.md` の `## develop` に libwebrtc と Examples の更新エントリを追加する

## 完了条件

- `ubuntu-26.04_x86_64` で SDK とテストがビルドできること
- Sora サーバーを必要としないテストが成功すること
- `examples/sumomo` がビルドできること
- `CHANGES.md` の `## develop` に libwebrtc と Examples の更新エントリが追加されていること
- GitHub Actions の CI と E2E テストが成功すること
