# HWA の使い方ドキュメントを追加する

- Created: 2026-09-11
- Completed: {YYYY-MM-DD}
- Branch: feature/update-hwa-documentation
- Polished: 2026-12-01

## 目的

Sora C++ SDK は 2025.2.0 で `SoraClientContextConfig` から `use_hardware_encoder` を削除し、デフォルトで libwebrtc 内蔵のエンコーダー / デコーダーを利用するようになった。HWA (ハードウェアアクセラレーション) の利用は C++ SDK の重要な機能であるため、`SoraClientContextConfig::video_codec_factory_config` で HWA を有効にする方法を `doc/` 以下に追加する。

## 現状

- `doc/` に HWA の使い方を説明したドキュメントはない (`doc/faq.md` に部分的な言及はある)
- `CHANGES.md` の 2025.2.0 に `[CHANGE] SoraClientContextConfig から use_hardware_encoder を削除` と、`SoraClientContextConfig::video_codec_factory_config` を適切に設定する必要がある旨が書かれているが、具体的な設定方法はドキュメント化されていない
- 設定に使う API は `include/sora/` に存在する
  - `SoraClientContextConfig::video_codec_factory_config` (型は `SoraVideoCodecFactoryConfig`)
  - `SoraVideoCodecFactoryConfig::preference` (`std::optional<VideoCodecPreference>`)
  - `SoraVideoCodecFactoryConfig::capability_config` (`VideoCodecCapabilityConfig`)
  - `VideoCodecImplementation` (`kInternal` / `kCiscoOpenH264` / `kIntelVpl` / `kNvidiaVideoCodec` / `kAmdAmf` / `kRaspiV4L2M2M` / `kCustom_1` から `kCustom_9`)
  - `GetVideoCodecCapability` / `CreateVideoCodecPreferenceFromImplementation` / `VideoCodecPreference::Merge` / `ValidateVideoCodecPreference`
  - `VideoCodecCapabilityConfig` の `cuda_context` / `amf_context` / `openh264_path` / `jni_env` / `get_custom_engines`
  - `SoraVideoCodecFactoryConfig` の `create_video_encoder` / `create_video_decoder` (`kCustom_*` を使う場合に必要)
- 組み込みの HWA を使う設定方法は次の 3 パターンがある
  1. libwebrtc 内蔵を使う場合は設定不要 (`preference` が `std::nullopt` のとき `kInternal` が使われる)
  2. 環境の HWA とコーデックが分かっている場合は `VideoCodecPreference::Codec` に実装を直接指定する
  3. 環境が固定されない場合は `GetVideoCodecCapability` で利用可能な実装を取得し、`CreateVideoCodecPreferenceFromImplementation` と `VideoCodecPreference::Merge` で設定する
  - `kCustom_*` は利用者が `create_video_encoder` / `create_video_decoder` と `get_custom_engines` を実装する別枠の方法であり、上記 3 パターンには含めない
- 実装を確認した結果、次の前提が分かっている
  - `preference` が `std::nullopt` の場合、`CreateVideoCodecFactory` は `GetVideoCodecCapability` の結果から `kInternal` の `VideoCodecPreference` を作る (`src/sora_video_codec_factory.cpp` の `CreateVideoCodecFactory`)
  - `kInternal` の実体はプラットフォームで異なる。macOS/iOS は `CreateMacVideoEncoderFactory` / `CreateMacVideoDecoderFactory` (VideoToolbox)、Android は `CreateAndroidVideoEncoderFactory` / `CreateAndroidVideoDecoderFactory` (MediaCodec)、それ以外は `webrtc::CreateBuiltinVideoEncoderFactory` / `webrtc::CreateBuiltinVideoDecoderFactory` (`src/sora_video_codec_factory.cpp` と `src/sora_video_codec.cpp`)。したがって `kInternal` は「ソフトウェア実装」とは限らない
  - `capability_config` は `GetVideoCodecCapability` の入力でもある。`cuda_context` が nullptr の場合、NVIDIA のデコーダーは非対応になり (`src/hwenc_nvcodec/nvcodec_video_decoder.cpp` の `IsSupported` は nullptr で false を返す)、Linux ではエンコーダーも非対応になる (`src/hwenc_nvcodec/nvcodec_video_encoder.cpp` の `IsSupported` は Linux で nullptr の場合 false を返す)。`amf_context` が nullptr の場合 AMD の engine は空、`openh264_path` が無い場合 OpenH264 の codec は全て false になる (`src/hwenc_amf/amf_video_codec.cpp` / `src/open_h264_video_codec.cpp`)。したがって capability を取得する前に必要なコンテキストを設定する
  - `cuda_context` は NVIDIA のデコーダーで必要。NVIDIA のエンコーダーは Linux では必要だが、Windows では DirectX を使うため必須ではない (`src/sora_video_codec_factory.cpp` のコメント)。`amf_context` は AMD AMF で必要、`openh264_path` は Cisco OpenH264 で必要。Intel VPL は SDK 内部で `VplSession::Create()` するため `capability_config` の設定は不要。Raspberry Pi の V4L2 M2M も設定不要
  - `VideoCodecCapabilityConfig` のコンストラクタは Android で `jni_env` を自動設定する (`src/sora_video_codec.cpp` の `VideoCodecCapabilityConfig::VideoCodecCapabilityConfig`)。`get_android_application_context` は `SoraClientContextConfig` 側の設定であり、映像ファクトリのためには不要
  - `VideoCodecPreference::Merge` は既存のコーデック型に対して、指定された encoder / decoder を上書きし、encoder または decoder が指定されている場合は parameters も上書きする。存在しない型は追加する (`src/sora_video_codec.cpp` の `VideoCodecPreference::Merge`)
  - `ValidateVideoCodecPreference` で preference が capability に対して妥当か検証できる。不正な preference では `CreateVideoCodecFactory` が `std::nullopt` を返し、`SoraClientContext::Create()` が nullptr を返す (`src/sora_video_codec_factory.cpp` / `src/sora_client_context.cpp`)
  - `skills/sora-cpp-sdk/SKILL.md` は `kInternal` を「ソフトウェア実装」と書いているが、上記の通り macOS/iOS/Android ではプラットフォームのハードウェア実装が使われる。doc ではこの点を正確に書く

## 設計方針

- `doc/hwa.md` に HWA の使い方を説明するドキュメントを新規追加する（`doc/faq.md` は Q&A 形式のため、ここへの追記はしない）
- 次の内容を記載する
  - デフォルト (libwebrtc 内蔵) の挙動。`preference` が `std::nullopt` の場合は `kInternal` が使われ、macOS/iOS は VideoToolbox、Android は MediaCodec などプラットフォームの実装になること
  - `VideoCodecPreference` に実装を直接指定する方法
  - `GetVideoCodecCapability` で利用可能な実装を取得して `VideoCodecPreference` を組み立てる方法。必要な `capability_config` を設定してから capability を取得すること
  - `CudaContext` / `AMFContext` / `openh264_path` など、実装ごとに必要なコンテキストの設定。`CudaContext` は NVIDIA のデコーダーで必要、NVIDIA のエンコーダーは Linux では必要だが Windows では不要、`AMFContext` は AMD AMF で必要、`openh264_path` は Cisco OpenH264 で必要、Intel VPL と Raspberry Pi V4L2 M2M は設定不要であること
  - `VideoCodecImplementation` の一覧。`kCustom_*` を使う場合は `create_video_encoder` / `create_video_decoder` と `get_custom_engines` が必要であること
  - `VideoCodecPreference::Merge` の上書きの挙動（既存の型は上書き、新しい型は追加）
  - `ValidateVideoCodecPreference` による検証と、不正な preference では `SoraClientContext::Create()` が nullptr を返すこと
- 実装の変化に追従できるよう、`include/sora/` の API を参照する形で書く

## 完了条件

- `doc/hwa.md` に HWA の使い方を説明したドキュメントが追加されていること
- libwebrtc 内蔵 / HWA を明示指定 / capability から組み立てる 3 パターンの設定方法と、`kInternal` のプラットフォーム別の挙動が記載されていること
- `VideoCodecImplementation` の一覧と、実装ごとに必要なコンテキストの設定が記載されていること
- `VideoCodecPreference::Merge` の上書きの挙動と、`ValidateVideoCodecPreference` による検証が記載されていること
