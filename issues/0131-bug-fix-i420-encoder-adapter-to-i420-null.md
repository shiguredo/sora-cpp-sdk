# I420EncoderAdapter::Encode が ToI420() の nullptr を検査せず null フレームバッファを下流へ渡す

- Created: 2026-12-21
- Completed: {YYYY-MM-DD}
- Branch: feature/fix-i420-encoder-adapter-to-i420-null
- Polished: 2026-12-21

## 目的

`src/i420_encoder_adapter.cpp` の `I420EncoderAdapter::Encode()` で、`kNative` な `VideoFrameBuffer::ToI420()` が `nullptr` を返した場合に null のフレームバッファを下流エンコーダへ渡さないようにする。

## 現状

`I420EncoderAdapter::Encode()` は `kNative` バッファを無条件に `ToI420()` で変換し、その結果を検査せず `frame.set_video_frame_buffer()` に渡している (`src/i420_encoder_adapter.cpp:32-40`):

```cpp
auto frame = input_image;
auto buffer = frame.video_frame_buffer();
if (buffer->type() == webrtc::VideoFrameBuffer::Type::kNative) {
  frame.set_video_frame_buffer(buffer->ToI420());
}
return encoder_->Encode(frame, frame_types);
```

`V4L2NativeBuffer::ToI420()` は未実装として明示的に `nullptr` を返す (`src/hwenc_v4l2/v4l2_native_buffer.cpp:66-69`)。また `I420EncoderAdapter` は `SoraVideoEncoderFactory::Create()` で `force_i420_conversion = true` (既定値) の場合に内側のエンコーダへ被せる (`src/sora_video_encoder_factory.cpp:147-149`、`include/sora/sora_video_encoder_factory.h:81`)。

そのため、libcamera のネイティブフレーム出力 (`libcamera_native_frame_output = true`) など `kNative` バッファを使い、かつ `force_i420_conversion` を明示的に無効化していない場合、`ToI420()` の `nullptr` がそのまま `frame.video_frame_buffer()` に設定される。内側の `SimulcastEncoderAdapter::Encode()` はスケーリングが必要な場合に `input_image.video_frame_buffer()` を取得して `src_buffer->Scale(...)` を呼ぶため、null 参照でクラッシュする。スケーリングが不要な場合も下流エンコーダが `frame.video_frame_buffer()` を参照すれば同様にクラッシュしうる。

例として sumomo は `use_libcamera_native` 指定時に `force_i420_conversion = false` を設定して回避している (`examples/sumomo/src/sumomo.cpp:1288-1293`) が、SDK の既定設定のままネイティブバッファを入力するとこの経路に入る。

## 設計方針

`ToI420()` の戻り値を `nullptr` チェックする。

- `auto i420 = buffer->ToI420();` の結果が null の場合はエラーログを出力し、`VIDEO_CODEC_ERROR` を返すか、元の `kNative` バッファを維持して下流エンコーダへ渡すかを設定仕様に基づいて決める
- どちらの場合も、`frame.video_frame_buffer()` に null を設定しない
- `force_i420_conversion = false` の既存経路 (`kNative` のまま内側のエンコーダへ渡す) と、`ToI420()` が成功する通常の `kNative` バッファの変換には回帰を持たせない
- `buffer == nullptr` の場合も同様に null 参照しないよう防御する

## 完了条件

- `VideoFrameBuffer::ToI420()` が `nullptr` を返した場合、null のフレームバッファが下流エンコーダへ渡らないこと
- `V4L2NativeBuffer` を `force_i420_conversion` 既定値のままエンコードしても SIGSEGV しないこと
- `ToI420()` が有効な I420 バッファを返す場合は従来どおり I420 変換されること
- Raspberry Pi の libcamera ネイティブフレーム出力と通常の I420 入力の両方でエンコードに回帰がないこと
