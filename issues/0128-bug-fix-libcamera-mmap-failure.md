# libcamera キャプチャの mmap 失敗を検査せずフレーム処理でクラッシュする

- Created: 2026-12-21
- Completed: {YYYY-MM-DD}
- Branch: feature/fix-libcamera-mmap-failure
- Polished: 2026-12-21

## 目的

`src/hwenc_v4l2/libcamera_capturer.cpp` のメモリ出力経路で `mmap()` の失敗 (`MAP_FAILED`) を検出し、無効なポインタを後続の画像変換へ渡さないようにする。

## 現状

`LibcameraCapturerImpl::StartCapture()` は `native_frame_output` が偽の場合、DMA バッファの fd を `mmap()` して `mapped_buffers_` に保存する (`src/hwenc_v4l2/libcamera_capturer.cpp:246-253`):

```cpp
if (config.native_frame_output) {
  mapped_buffers_[buffer].push_back(Span{nullptr, (int)size, fd});
} else {
  void* memory =
      mmap(NULL, size, PROT_READ | PROT_WRITE, MAP_SHARED, fd, 0);
  mapped_buffers_[buffer].push_back(
      Span{static_cast<uint8_t*>(memory), (int)size, 0});
}
```

`mmap()` は失敗時に `MAP_FAILED` (`(void*)-1`) を返すが、ここでは検査されていない。`MAP_FAILED` は `nullptr` ではないため、`requestComplete()` (`libcamera_capturer.cpp:343-400`) の `if (buffers[0].buffer != nullptr)` は真になり、メモリ出力として扱われる。そして 379-389 行目で `src_y = buffers[0].buffer` をそのまま `libyuv::I420Scale()` へ渡すため、無効なアドレスを読み込んで SIGSEGV になる。

再現条件は、`LibcameraCapturerConfig::native_frame_output` が偽 (既定値) で、`mmap()` が失敗することである。fd の不正、メモリ不足、マッピング制限などで発生しうる。`ReleaseLibcamera()` の `munmap()` も `MAP_FAILED` を渡してエラーになるが、こちらは致命的ではない。

## 設計方針

`mmap()` の直後に `MAP_FAILED` を確認する。

- `memory == MAP_FAILED` の場合は `errno` を含むエラーログを出力し、`StartCapture()` を失敗 (`-1`) にする
- 途中まで `mapped_buffers_` に追加したエントリがあるため、失敗時は `ReleaseLibcamera()` または同等のクリーンアップで既存マッピングを解放する
- `Span` に保存する `length` の負値・オーバーフローと、`size` が 0 以下になるケースも合わせて検証する
- 正常にマッピングできた場合の `mapped_buffers_` の構造と `requestComplete()` の処理は変更しない

## 完了条件

- `mmap()` が `MAP_FAILED` を返した場合、`StartCapture()` がエラーを返し、後続の `requestComplete()` で無効なポインタが使用されないこと
- 失敗した場合は既にマップ済みの領域が `munmap()` されること
- `mmap()` 成功時は従来どおりフレームが I420 へ変換されること
- libcamera 実機でカメラキャプチャに回帰がないこと
