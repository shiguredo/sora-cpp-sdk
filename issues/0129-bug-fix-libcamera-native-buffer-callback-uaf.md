# libcamera の V4L2NativeBuffer 破棄コールバックが生ポインタを捕捉して use-after-free になる

- Created: 2026-12-21
- Completed: {YYYY-MM-DD}
- Branch: feature/fix-libcamera-native-buffer-callback-uaf
- Polished: 2026-12-21

## 目的

`src/hwenc_v4l2/libcamera_capturer.cpp` のネイティブフレーム出力経路で、フレームバッファの破棄時に呼ばれるコールバックが `LibcameraCapturerImpl*` と `libcamerac_Request*` を生ポインタで保持しているため、キャプチャラー破棄後に use-after-free が発生するのを防ぐ。

## 現状

`requestComplete()` は `native_frame_output` が真の場合、`V4L2NativeBuffer` を生成し、その破棄コールバックに `this` と `request` を生ポインタで捕捉させている (`src/hwenc_v4l2/libcamera_capturer.cpp:401-420`):

```cpp
frame_buffer = webrtc::make_ref_counted<V4L2NativeBuffer>(
    webrtc::VideoType::kI420, width, height, adapted_width, adapted_height,
    buffers[0].fd, nullptr, buffers[0].length, stride,
    [this, request]() { queueRequest(request); });
```

`V4L2NativeBuffer` は `on_destruction` を `shared_on_destruction_` に保持し、バッファの最後の参照が解放されたときに呼び出す (`src/hwenc_v4l2/v4l2_native_buffer.cpp:30-33`)。`CropAndScale()` で作られたコピーも同じコールバックを共有する (`v4l2_native_buffer.cpp:72-82`)。

一方 `LibcameraCapturerImpl::~LibcameraCapturerImpl()` は `ReleaseLibcamera()` を呼び、`StopCapture()` と `requests_.clear()` の後にオブジェクトを破棄する (`libcamera_capturer.cpp:124-126`、`166-187`)。`V4L2NativeBuffer` は WebRTC のエンコーダやフレームパイプラインへ渡されるため、キャプチャラーより長く生存しうる。キャプチャラー破棄後にフレームバッファが解放されると、破棄コールバックがすでに破棄された `this` の `queueRequest()` を呼び出す。このとき `this` だけでなく、`StopCapture()` の `requests_.clear()` で所有者がいなくなった `request` も生ポインタとして参照されるため、二重に use-after-free の原因になる。

再現条件は、`LibcameraCapturerConfig::native_frame_output` が真の状態で、`V4L2NativeBuffer` を保持するフレームが残っているうちに `LibcameraCapturerImpl` が破棄されることである。キャプチャ停止・再接続・アプリ終了時に発生しうる。

## 設計方針

破棄コールバックが参照する `LibcameraCapturerImpl` と `libcamerac_Request` の生存期間を保証する。

- `request` は `requests_` が所有する `std::shared_ptr<libcamerac_Request>` から取得し、コールバックに `std::shared_ptr` (または同等の寿命トークン) を値キャプチャする
- `this` は生ポインタで捕捉せず、キャプチャラーの状態を共有する `std::shared_ptr<State>` の `weak_ptr` を捕捉するなど、キャプチャラー破棄後は安全に no-op になる仕組みにする
- `requests_` のクリアや `StopCapture()` とコールバック実行が並行しても、ミューテックス等で `camera_` / `camera_started_` / `request` の状態を保護する
- `LibcameraCapturerImpl` を `scoped_refptr` でコールバックに保持して延命する場合は、`ReleaseLibcamera()` を `StopCapture()` とは別に明示的に呼び、カメラを停止した後もフレームの破棄コールバックが安全に処理できるようにする
- バッファがキャプチャラーより先に破棄される正常系では従来どおり `queueRequest()` が呼ばれること

## 完了条件

- キャプチャラー破棄後に `V4L2NativeBuffer` が破棄されても、破棄コールバックが解放済みの `this` や `request` を参照しないこと
- `native_frame_output` が真の状態で、キャプチャ停止・再接続・クライアント終了を繰り返しても AddressSanitizer で use-after-free が検出されないこと
- キャプチャラー生存中の通常のフレーム返却・再キューイングに回帰がないこと
- libcamera 実機でカメラキャプチャが継続して動作すること
