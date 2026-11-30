# ステレオ音声を送信できるようにする

- Created: 2026-09-11
- Completed: {YYYY-MM-DD}
- Branch: feature/fix-stereo-audio-send
- Polished: 2026-11-30

## 目的

ステレオマイクで入力した音声を左右のチャネルを保ったまま Sora へ送信できるようにする。`SoraClientContext::Create` は録音デバイスの列挙・選択後にステレオ録音の設定を再適用していないため、macOS や Linux では 2 チャネルの録音デバイスを使用しても ADM の録音がモノラルになる経路があり、2 チャネルで送信しても左右が同じ音になる問題を修正する。

## 現状

### 送信側の設定

- `AudioSendStream::ConfigureStream` のログでは `num_channels: 2` かつ `parameters` に `stereo: 1` が含まれており、送信設定と SDP はステレオになっている
- 一方で AEC3 のログは `num capture channels: 1` であり、ADM の録音がモノラルになっている。2 チャネルで送信しても左右が同じ音になる

### ADM のステレオ録音

- `src/sora_client_context.cpp` の `SoraClientContext::Create` は `sora::CreateAudioDeviceModule` で ADM を生成して `dependencies.adm` に設定する
- `src/audio_device_module.cpp` の `CreateAudioDeviceModule` はプラットフォーム既定の ADM を返すだけで、チャネル数の設定をしていない。ADM の `Init()` 前なので `SetStereoRecording()` は呼べない (`AudioDeviceModuleImpl::SetStereoRecording` は初期化済みでないと失敗する)
- `SoraClientContext::Create` は `ConnectionContext::MediaEngineReference` を作成する経路があり、その中の `WebRtcVoiceEngine::Init` -> `adm_helpers::Init` が既定の録音デバイスに対して `InitMicrophone` / `StereoRecordingIsAvailable` / `SetStereoRecording(available)` を呼ぶ
- `SoraClientContext::Create` はその後 `get_audio_devices` で `RecordingIsAvailable` を呼び、`set_audio_device` で `audio_recording_device` のデバイスを `SetRecordingDevice` し、指定デバイスに対して `InitMicrophone` を呼ぶが、`SetStereoRecording` を再適用していない
- `RecordingIsAvailable` は Linux ALSA の `AudioDeviceLinuxALSA::RecordingIsAvailable` で `_recChannels` を 1 に設定して `InitRecording` を試すため、モノラルの初期化が成功した場合は `_recChannels` が 1 のまま残る。macOS の `AudioDeviceMac::InitRecording` も、既定のデバイスが 1 チャネルの場合は `_recChannels` を 1 に戻す
- そのため、macOS や Linux では、`audio_recording_device` の指定の有無にかかわらず、既定のデバイスが 1 チャネルの場合や Linux ALSA の `RecordingIsAvailable` が `_recChannels` を 1 に戻す場合に ADM の録音がモノラルになる
- `dependencies.adm->SetStereoRecording(1)` を `MediaEngineReference` 作成前に呼んでも、`adm_helpers::Init` が `StereoRecordingIsAvailable` の結果で上書きし、`RecordingIsAvailable` が再度 `_recChannels` を変更するため効果がない
- macOS の ADM (`audio_device_mac.cc`) は録音チャネル数の既定値が 1 (`N_REC_CHANNELS = 1`) であり、`SetStereoRecording(true)` で `_recChannels` を 2 にしても、`InitRecording` でデバイスの入力チャネル数が 2 未満の場合は `Stereo recording unavailable on this device` を出力して `SetRecordingChannels(1)` になる。`StereoRecordingIsAvailable` は `AudioMixerManagerMac` の入力チャネル数が 2 の場合のみ true を返す
- `webrtc::AudioProcessing::Config` の `pipeline.multi_channel_capture` は既定値が `true` であり、true を設定しても挙動は変わらない。APM 側はマルチチャネル入力を処理できるが、ADM からの入力がモノラルのため録音はモノラルになる
- 検証環境: sumomo (macOS)、FHD Camera Microphone を使用（この環境では録音が 1 チャネルになり、ステレオ送信の確認には入力チャネル数が 2 のデバイスが必要）

## 設計方針

- `SoraClientContext::Create` の `network_thread_->BlockingCall` 内で録音デバイスの列挙と選択が完了した後、最終的な録音デバイスに対して `StereoRecordingIsAvailable` を呼び、true なら `SetStereoRecording(true)`、false なら `SetStereoRecording(false)` を呼ぶ。`audio_recording_device` の指定有無にかかわらず、`use_audio_device` が true の場合に適用する
- 指定デバイスがある場合は、`set_audio_device` の `SetRecordingDevice` と `InitMicrophone` の後に設定する。指定がない場合も、`get_audio_devices` の `RecordingIsAvailable` が `_recChannels` を変更している可能性があるため、`set_audio_device` の後に設定する
- `SetStereoRecording` は音声送信のための `InitRecording` より前に呼ぶ。`get_audio_devices` の `RecordingIsAvailable` も `InitRecording` を呼ぶが、`StopRecording` で終了するため、その後に `SetStereoRecording` を呼べばよい。音声送信の `InitRecording` は `SetRecordingDevice` 後、最初の音声送信時に `WebRtcVoiceSendChannel::SetSend` から呼ばれる
- `StereoRecordingIsAvailable` が -1 を返す場合は WARNING ログを出力し、ADM の現在の設定に任せる。`SetStereoRecording` が失敗した場合も WARNING ログを出力して接続を継続する
- `CreateAudioDeviceModule` は ADM の `Init()` 前なので、ステレオ録音の設定は行わない。変更対象は `src/sora_client_context.cpp` の `SoraClientContext::Create` とする
- `use_audio_device` が false の場合、`configure_dependencies` で ADM が差し替えられていなければ `StereoRecordingIsAvailable` / `SetStereoRecording` を呼ばない。差し替えられた場合は、差し替え後の ADM に対して同じ設定を行う
- AudioProcessing の `pipeline.multi_channel_capture` は既定値の true のままでよい。設定変更は不要
- macOS は前述のとおり `StereoRecordingIsAvailable` が `AudioMixerManagerMac` の入力チャネル数に依存する。Windows の `AudioDeviceWindowsCore` は `StereoRecordingIsAvailable` が常に true を返して既定で 2 チャネル、Linux ALSA は `_recChannels` の既定値が 2、Linux PulseAudio は `StereoRecordingIsAvailable` がデバイスのチャネル数に依存する
- ステレオ送信の確認は、左右差が分かる音声を Sora 経由で受信し、左右の diff で判定する。マイクロフォンの入力が 1 チャネルの場合はステレオ録音にならないため、確認には `StereoRecordingIsAvailable` が true になる入力チャネル数が 2 のデバイスを使用し、受信側は sora-js-sdk の `e2e-tests/fake_stereo_audio` と同じく左右チャネルの支配周波数の差で判定するクライアントを利用する

## 完了条件

- 2 チャネルの録音デバイスを指定した場合、ADM の録音が 2 チャネルになり（AEC3 のログで `num capture channels: 2` が出力されること）、ステレオマイクからの入力を左右のチャネルを保ったまま Sora へ送信できること
- 送信した音声を受信側で確認し、左右差が保たれていること
- `audio_recording_device` 未指定の場合、既定の録音デバイスが 2 チャネルならステレオ録音が有効になり、1 チャネルならモノラルのままであること
- 1 チャネルの録音デバイスを指定した場合に、既存のモノラル挙動に回帰がないこと
- `use_audio_device` が false のダミー ADM で `SoraClientContext::Create` が成功すること
- `CHANGES.md` の `## develop` に `[FIX]` エントリを追記すること
