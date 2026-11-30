# Android の Emulator で test アプリを動かして fake 映像を送信できるか確認する

- Created: 2026-09-11
- Completed: YYYY-MM-DD
- Branch: feature/add-android-emulator-fake-video
- Polished: 2026-11-30
- Reporter: @zztkm

## 目的

Android のエミュレータ上で `test/android` の test アプリを動かし、HWA を使わず SW エンコーダーで fake 映像を Sora へ送信できるかを確認する。実機を用意せずに Android の動作確認や CI でのテストができるかどうかの判断材料にする。

## 現状

- `test/android/app/src/main/cpp/native-lib.cpp` の `Java_jp_shiguredo_hello_MainActivity_run` は `SoraClientContext` を生成して `HelloSora::Run()` を呼び出す。映像入力は `test/hello.cpp` の `HelloSora::Run()` が生成する `sora::FakeVideoCapturer` であり、カメラは使わない
- `HelloSora::Run()` は `HelloSoraConfig` の `capture_width` / `capture_height` (既定 1024 x 768) で fake 映像を生成する
- Android の動画エンコーダーは `src/sora_video_codec_factory.cpp` の `CreateVideoCodecFactory` 内、`SORA_CPP_SDK_ANDROID` 分岐で `CreateAndroidVideoEncoderFactory(jni_env)` を生成する。`jni_env` が nullptr の場合は factory が nullptr になる
- `VideoCodecCapabilityConfig` のコンストラクタは Android で `jni_env = GetJNIEnv()` を設定する (`src/sora_video_codec.cpp`)。`JNI_OnLoad` (`test/android/app/src/main/cpp/jni_onload.cc`) が先に実行される test アプリでは `jni_env` は nullptr にならず、`CreateAndroidVideoEncoderFactory` が生成される
- `CreateAndroidVideoEncoderFactory` は libwebrtc の Java `DefaultVideoEncoderFactory` を生成する (`src/android/android_video_factory.cpp`)。この factory は VP8 / VP9 / AV1 についてはソフトウェアエンコーダーへのフォールバックを持つが、H.264 のソフトウェアエンコーダーを持たない。そのため、既定の H.264 のままではエミュレータで H.264 の HWA が使えない場合に映像を送信できない
- ソフトウェアエンコーダー (`webrtc::CreateBuiltinVideoEncoderFactory()` が生成する libwebrtc 内蔵の実装) が対応するのは VP8 / VP9 / AV1 のみであり、H.264 は非対応である (`skills/sora-cpp-sdk/SKILL.md` の HWA 対応表: `kInternal` は VP8 / VP9 / AV1)。一方 `test/hello.h` の `HelloSoraConfig` の `video_codec_type` は `"H264"` が既定であり、`native-lib.cpp` は設定していない。そのためエンコーダーを SW へ差し替える際は、コーデックの変更も必要である
- `test/android/app/build.gradle` は `abiFilters 'arm64-v8a'` と `-DANDROID_ABI=arm64-v8a` のみをビルドし、`WEBRTC_LIBRARY_DIR` も `_install/android/release/webrtc/lib/arm64-v8a` を指す。`run.py` の Android ビルドも `-DANDROID_ABI=arm64-v8a` を固定し、`arm64-v8a` の `libwebrtc.a` を使う。`skills/sora-cpp-sdk/SKILL.md` も Android は arm64 のみを対応としている。Apple Silicon のエミュレータは arm64-v8a を実行できるが、x86_64 のエミュレータを使う場合は SDK 側 (webrtc-build のビルド引数と `run.py`) と test アプリ側の両方で x86_64 をビルドする必要がある。GitHub-hosted の Linux runner (ubuntu-24.04) は x86_64 のため、CI でエミュレータを使う場合は x86_64 の ABI 対応が前提になる
- `test/android/app/src/main/java/jp/shiguredo/hello/MainActivity.java` は CAMERA と RECORD_AUDIO のパーミッションを要求し、両方が許可された後に `run()` を呼ぶ。fake 映像のみでカメラは使わないが、エミュレータではこの 2 つの許可が必要である
- `test/android/app/src/main/cpp/native-lib.cpp` の signaling URL と channel ID はプレースホルダ ("シグナリングURL" / "チャンネルID") のため、実際に送信するには設定が必要である
- 既存の GitHub Actions に Android エミュレータを起動するワークフローはない

## 設計方針

最初のステップとして、HWA を使わず SW で動くようにするために `src/sora_video_codec_factory.cpp` の `CreateVideoCodecFactory` 内の `SORA_CPP_SDK_ANDROID` 分岐を `webrtc::CreateBuiltinVideoEncoderFactory()` に差し替えた状態で、エミュレータでの送信を確認する。この時点では Android HWA を切り捨てて検証を優先する。VP8 / VP9 に変更すれば Java factory の SW フォールバックでも動く可能性があるが、本 issue では HWA を確実に排除して libwebrtc 内蔵の SW エンコーダーを使うため、factory の差し替えも行う。

なお `CreateVideoCodecFactory` のデコーダー分岐は今回の検証対象外とし、変更しない (test アプリの role は sendonly のためデコーダーは使われない)。`src/sora_video_codec.cpp` の `GetVideoCodecCapability` も Android 分岐で `CreateAndroidVideoEncoderFactory` を使うため、capability のログは Android factory 由来のままになる。今回の差し替えは encoder factory の生成だけで、capability の列挙は変えない。

あわせて、test アプリが送信するコーデックを VP8 または VP9 へ変更する。`test/hello.h` の `HelloSoraConfig` は `video_codec_type` の既定値が `"H264"` であり、SW ビルトインエンコーダーは H.264 非対応のため、差し替えだけではエンコーダー生成に失敗し、送信できない (コーデックは `native-lib.cpp` の `HelloSoraConfig` に設定する)。

検証時は `test/android/app/src/main/cpp/native-lib.cpp` の `config.signaling_urls` と `config.channel_id` を実際の値に書き換える。`MainActivity` は CAMERA と RECORD_AUDIO の許可を要求するため、エミュレータ上で許可を与えてから `run()` が呼ばれるようにする。

送信を確認できた後に、エミュレータや HWA 非対応環境を検出して SW エンコーダーを選ぶ方法、`CreateAndroidVideoEncoderFactory` を残したまま切り替える方法を検討する。この切り替え方法の決定は本 issue の完了条件には含めず、検証結果を踏まえて別途判断する。検証用のコード変更は `Branch:` のブランチにコミットする。fake 映像は既存の `sora::FakeVideoCapturer` をそのまま使い、エミュレータで HWA に依存しないことだけを変える。

## 完了条件

- Android エミュレータ上で test アプリが起動し、`FakeVideoCapturer` の fake 映像が Sora へ送信され、受信側で確認できること (受信側は、同じ channel ID で接続した別クライアント、例えば PC 上の sumomo を `--role recvonly` で起動するなど)
- 送信できない場合は、どの段階 (エンコーダー初期化、JNI、ABI、パーミッション、signaling URL / channel ID の設定、ネットワーク) で失敗するかを特定し、次の対応を判断できる状態になっていること
- 確認に使ったエミュレータ (ABI、OS バージョン) と手順を issue に記録すること。手順には、エミュレータの起動、APK のインストール、CAMERA / RECORD_AUDIO の許可、`native-lib.cpp` の signaling URL / channel ID の設定を含める
