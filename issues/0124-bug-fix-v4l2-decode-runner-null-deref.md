# V4L2DecodeConverter::Init が runner_ の nullptr を無視して Decode でクラッシュする

- Created: 2026-12-21
- Completed: {YYYY-MM-DD}
- Branch: feature/fix-v4l2-decode-runner-null-deref
- Polished: 2026-12-21

## 目的

`src/hwenc_v4l2/v4l2_converter.cpp` の `V4L2DecodeConverter::Init()` で `V4L2Runner::Create()` が `nullptr` を返した場合に初期化エラーとして扱い、後続の `V4L2DecodeConverter::Decode()` で `runner_` を null 参照してクラッシュするのを防ぐ。

## 現状

`V4L2DecodeConverter::Init()` はソース変更イベント用のコールバックを渡して `V4L2Runner::Create()` を呼び、その戻り値を検査せずに `WEBRTC_VIDEO_CODEC_OK` を返す (`src/hwenc_v4l2/v4l2_converter.cpp:563-617`):

```cpp
runner_ = V4L2Runner::Create(
    runner_name, fd_, src_buffers_.count(), V4L2_MEMORY_MMAP,
    V4L2_MEMORY_MMAP,
    [this, dst_export_dmafds]() {
      ...
    });

return WEBRTC_VIDEO_CODEC_OK;
```

`V4L2Runner::Create()` は `on_change_resolution` が指定されている場合に `VIDIOC_SUBSCRIBE_EVENT` を発行し、失敗すると `nullptr` を返す (`src/hwenc_v4l2/v4l2_runner.cpp:33-39`):

```cpp
if (ioctl(fd, VIDIOC_SUBSCRIBE_EVENT, &sub) < 0) {
  RTC_LOG(LS_ERROR) << "Failed to subscribe to V4L2_EVENT_SOURCE_CHANGE";
  return nullptr;
}
```

一方 `V4L2DecodeConverter::Decode()` は `runner_` を検査せずに参照する (`v4l2_converter.cpp:675-679`):

```cpp
int V4L2DecodeConverter::Decode(...) {
  std::optional<int> index = runner_->PopAvailableBufferIndex();
```

そのため `VIDIOC_SUBSCRIBE_EVENT` が失敗したデバイスでは `Init()` が成功扱いになり、`V4L2H264Decoder::Configure()` も `true` を返す (`src/hwenc_v4l2/v4l2_h264_decoder.cpp:38-44`)。最初の `Decode()` 呼び出しで `runner_` が null のままメンバ関数が呼ばれ、SIGSEGV になる。`V4L2H264Encoder` の MJPEG デコーダ経由 (`src/hwenc_v4l2/v4l2_h264_encoder.cpp:98-100`) でも同じ経路を通る。

## 設計方針

`V4L2DecodeConverter::Init()` で `V4L2Runner::Create()` の直後に nullptr チェックを追加する。

- `runner_ == nullptr` の場合は `VIDIOC_STREAMON` 済みの出力ストリームを停止し、エラーログを出力して `WEBRTC_VIDEO_CODEC_ERROR` を返す
- `Create()` のラッパーは `Init()` の失敗時に `std::shared_ptr<V4L2DecodeConverter>` を破棄するため、デストラクタ経由でバッファ・fd のクリーンアップが行われることを確認する
- `V4L2DecodeConverter::Decode()` の先頭にも `runner_ == nullptr` の防御を追加し、初期化されていないインスタンスが渡された場合に `WEBRTC_VIDEO_CODEC_UNINITIALIZED` を返す
- `V4L2H264Decoder::Configure()` が `false` を返すことで、上位の WebRTC デコーダ初期化が失敗を検知できるようにする
- イベント購読が成功する正常なデバイスでは既存の動作を変更しない

## 完了条件

- `VIDIOC_SUBSCRIBE_EVENT` が失敗し `V4L2Runner::Create()` が `nullptr` を返した場合、`V4L2DecodeConverter::Init()` が `WEBRTC_VIDEO_CODEC_ERROR` を返すこと
- `V4L2DecodeConverter::Create()` が `nullptr` を返し、`V4L2H264Decoder::Configure()` が `false` を返すこと
- 上記の状態で `Decode()` が呼ばれても `runner_` の null 参照が発生しないこと
- `VIDIOC_SUBSCRIBE_EVENT` が成功する環境で H.264 / MJPEG デコードに回帰がないこと
