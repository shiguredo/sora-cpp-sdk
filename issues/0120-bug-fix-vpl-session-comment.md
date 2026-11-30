# ヘッダの Intel VPL のコメントが削除済みの vpl_session を参照しているのを修正する

- Created: 2026-12-01
- Completed: {YYYY-MM-DD}
- Branch: feature/fix-vpl-session-comment
- Polished: 2026-12-01

## 目的

`include/sora/sora_video_codec_factory.h` の `SoraVideoCodecFactoryConfig::capability_config` のコメントが、`VideoCodecCapabilityConfig` から削除済みの `vpl_session` を参照している。Intel VPL を使うには `capability_config` に VPL 用の値を設定する必要があると誤解させるため、コメントを現行の API に合わせる。

## 現状

- `include/sora/sora_video_codec_factory.h` の `capability_config` のコメントに「例えば Intel VPL を利用したい場合、capability_config.vpl_session に値を設定する必要がある」とある
- `VideoCodecCapabilityConfig` には `vpl_session` が存在しない (`include/sora/sora_video_codec.h`)
- Intel VPL のセッションは `GetVideoCodecCapability` と `CreateVideoCodecFactory` が `VplSession::Create()` で生成しており、`capability_config` に VPL 用の値を設定する必要はない (`src/sora_video_codec.cpp` / `src/sora_video_codec_factory.cpp`)
- `vpl_session` は以前の `VideoCodecCapabilityConfig` に存在したが、VPL のセッションを共通化してはいけないことが判明したため削除された (`git log` の `VPL のセッションは共通化してはいけなかった`)

## 設計方針

- `include/sora/sora_video_codec_factory.h` の `capability_config` のコメントから `vpl_session` への言及を削除し、Intel VPL は `capability_config` の設定が不要であることを示す
- `capability_config` のコメントのうち、`VideoCodecCapability` を生成するために必要なエンコーダ/デコーダのコンテキストに関する記述は変えない

## 完了条件

- `include/sora/sora_video_codec_factory.h` のコメントが `VideoCodecCapabilityConfig` に存在しないフィールドを参照していないこと
- `include/sora/sora_video_codec_factory.h` のコメントに Intel VPL は `capability_config` の設定が不要である旨が書かれていること
- `include/sora/sora_video_codec_factory.h` のコメントに `vpl_session` への言及が残っていないこと
