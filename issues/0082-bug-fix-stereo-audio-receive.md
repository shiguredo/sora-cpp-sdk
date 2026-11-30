# ステレオ音声を受信できるようにする

- Created: 2026-09-11
- Completed: {YYYY-MM-DD}
- Branch: feature/fix-stereo-audio-receive
- Polished: 2026-11-30

## 目的

recvonly でステレオ音声を受信し、左右のチャネルを保って再生できるようにする。現状は answer SDP に `stereo=1` が含まれないため、libwebrtc の opus デコーダがモノラルになり、Sora もステレオ送信を選択しない。

## 現状

- Sora C++ SDK の recvonly の answer SDP の `a=fmtp:109` に `stereo=1` が含まれず、`a=fmtp:109 minptime=10;useinbandfec=1` となっている
- 実行コマンド: `./sumomo --signaling-url wss://sora.example.com/signaling --role recvonly --channel-id sora --use-sdl` (macOS)
- Chrome / Firefox でも同様に answer SDP に `stereo=1` が含まれない
- sora-js-sdk の e2e-tests/fake_stereo_audio は、受信音声の左右チャネルの支配周波数の差からステレオ受信を判定しており、`forceStereoOutput` による answer SDP の書き換えでステレオ受信を確認している
- Sora C++ SDK は `src/session_description.cpp` の `SessionDescription::CreateAnswer` で `webrtc::PeerConnectionInterface::CreateAnswer` の結果をそのまま `SetLocalDescription` しており、SDP を書き換えていない
- `SessionDescription::CreateAnswer` の `on_success` に渡された `desc` を `src/sora_signaling.cpp` が `desc->ToString()` して Sora へ送る。`SetLocalDescription` に渡す description と Sora へ送る answer SDP は同じ `desc` である
- libwebrtc m159 の opus の既定の `SdpAudioFormat` は `{"opus", 48000, 2, {{"minptime", "10"}, {"useinbandfec", "1"}}}` であり、`stereo` を含まない (`api/audio_codecs/opus/audio_decoder_opus.cc` の `AudioDecoderOpus::AppendSupportedDecoders`)。`stereo=1` がない場合、libwebrtc の opus デコーダは既定で 1 チャネルになる (`AudioDecoderOpus::MakeAudioDecoder` の `config.num_channels.value_or(GetDefaultNumChannels(...))`)。フィールドトライアル `WebRTC-Audio-OpusDecodeStereoByDefault` を有効にすると 2 チャネルになるが、既定では 1 チャネルである
- `WebRtcVoiceSendChannel::WebRtcAudioSendStream::UpdateSendCodecSpec` は `stereo=1` がある場合だけ 2 チャネルでエンコードする。answer に `stereo=1` がないと Sora はステレオ送信を選択しない
- 0089 は `issues/pending/0089-test-stereo-receive-detection.md` にあり、現時点では pending である。0089 の Pending 理由には 0082 が pending と書かれているが、0082 は open であり、0082 の実装で方針が決まれば 0089 を再開できる
- 対応するソース: `src/session_description.cpp`、`src/sora_signaling.cpp`

## 設計方針

- libwebrtc m159 の opus の既定の `SdpAudioFormat` は `minptime=10;useinbandfec=1` のみで `stereo` を含まない。現状の answer の `a=fmtp` も `minptime=10;useinbandfec=1` であり、`stereo=1` が入らない。SDK 側で answer SDP を書き換えて `stereo=1` を追加する
- 書き換えは sora-js-sdk の `src/utils.ts` の `addStereoToFmtp` と同様に、answer SDP の audio m-line が `a=recvonly` で opus の `a=rtpmap` と `a=fmtp` がある場合に、その opus の PT に対応する `a=fmtp` に `stereo=1` を追加する。`stereo=1` が既にある場合は追加せず、`stereo=0` がある場合は `stereo=1` に置き換える。PT は offer によって変わるため、`a=rtpmap` から opus の PT を特定する
- sora-js-sdk は `a=setup:active` も条件にしているが、C++ SDK の answer の setup は offer によって変わるため、`a=recvonly` と opus の `a=fmtp` を条件にする
- 書き換えは `SessionDescription::CreateAnswer` で行う。`webrtc::CreateSessionDescription(webrtc::SdpType::kAnswer, 書き換え後の SDP, &error)` で新しい description を作成し、その description を `SetLocalDescription` と `on_success` の両方に渡す。元の `desc` は `SetLocalDescription` に渡さないため解放する。`webrtc::CreateSessionDescription` が失敗した場合は `on_failure` を呼ぶ
- `SetLocalDescription` に渡す description の `stereo=1` は、libwebrtc の受信チャネルの opus デコーダを 2 チャネルにするために必要である (`BaseChannel::SetLocalContent` -> `SetReceiverParameters` -> `WebRtcVoiceReceiveChannel::SetRecvCodecs`)。`stereo=1` がない場合、libwebrtc の opus デコーダは既定で 1 チャネルになる (`AudioDecoderOpus::MakeAudioDecoder` の `config.num_channels.value_or(GetDefaultNumChannels(...))`)
- `on_success` に渡す description の `stereo=1` は、Sora がステレオ送信を選択するために必要である (`WebRtcVoiceSendChannel::WebRtcAudioSendStream::UpdateSendCodecSpec` は `stereo=1` がある場合だけ 2 チャネルでエンコードする)
- 書き換えは recvonly の answer に限定する。sendonly の answer は変更しない。sendrecv の受信は本 issue の範囲外とする。`SessionDescription::CreateAnswer` はすべての role で呼ばれるため、answer SDP の audio m-line の `a=recvonly` を条件にする
- 受信側の再生がステレオになるかを左右差で確認する。検証には sora-js-sdk の e2e-tests/fake_stereo_audio を送信側に使う。C++ SDK / sumomo 側で左右差を判定する手段は 0089 で用意するが、0089 は pending のため、0089 が完了するまでは sumomo の再生音で左右差を耳で確認する。0089 が完了したら、その判定手段で確認する
- libwebrtc 側の対応が必要かは、SDK 側の書き換えで完了条件を満たすかを確認して判断する。SDK 側の書き換えで完了条件を満たす場合は、libwebrtc 側の変更は本 issue の範囲外とする

## 完了条件

- Sora へ送信する answer SDP と `SetLocalDescription` に渡す answer SDP の recvonly の opus に `stereo=1` が含まれること
- `stereo=1` の追加は recvonly の answer を対象とし、sendonly の answer は変わらないこと。sendrecv の受信は本 issue の範囲外とする
- ステレオ音声を受信し、左右差を保って再生できること (0089 が完了している場合は 0089 の判定手段で確認する。0089 が未完了の間は sora-js-sdk の fake_stereo_audio を送信側に使い、sumomo の再生音で左右差を確認する)
- モノラルの音声は左右が同じ音声として再生され、既存挙動に回帰がないこと
- `CHANGES.md` の `## develop` に `[FIX]` エントリを追記すること
