# V4L2DecodeConverter::Decode が入力サイズをバッファ長と照合せずバッファオーバーフローする

- Created: 2026-12-21
- Completed: {YYYY-MM-DD}
- Branch: feature/fix-v4l2-decode-converter-memcpy-overflow
- Polished: 2026-12-21

## 目的

`src/hwenc_v4l2/v4l2_converter.cpp` の `V4L2DecodeConverter::Decode()` で、入力ビットストリームのサイズが出力 MMAP バッファの長さを超えてもそのまま `memcpy()` しているため、バッファ外への書き込みを防ぐ。

## 現状

`V4L2DecodeConverter::Decode()` は、RTP から渡された圧縮データを `src_buffers_` の MMAP 領域へ `memcpy()` している (`src/hwenc_v4l2/v4l2_converter.cpp:675-703`):

```cpp
auto& buffer = src_buffers_.at(*index);
memcpy(buffer.planes[0].start, data, size);
buffer.planes[0].sizeimage = size;

v4l2_buf.m.planes[0].bytesused = buffer.planes[0].sizeimage;
```

`buffer.planes[0].start` と `buffer.planes[0].length` は `V4L2Buffers::Allocate()` で `mmap()` した領域とその長さである (`src/hwenc_v4l2/v4l2_buffers.cpp:56-65`)。`src_buffers_.Allocate()` は `sizeimage = 512 << 10` を要求して呼ばれるが (`v4l2_converter.cpp:539-548`)、ドライバが実際に返す長さは要求値と同じとは限らず、符号化フレームも 512 KiB 以下とは限らない。

`Decode()` は次のいずれも検査していない:

- `size < 0` でないこと
- `size == 0` でないこと (0 の場合は `data` が null の可能性)
- `static_cast<size_t>(size) <= buffer.planes[0].length` であること
- `buffer.planes[0].start` が有効なマップ領域であること

さらに呼び出し元の `V4L2H264Decoder::Decode()` は `input_image.size()` (`size_t`) を `int size` 引数へそのまま渡している (`src/hwenc_v4l2/v4l2_h264_decoder.cpp:60-61`)。`INT_MAX` を超える入力では負の値に変換され、`memcpy()` の第 3 引数が `size_t` へ変換されて巨大な長さになる。MJPEG デコーダ経由 (`src/hwenc_v4l2/v4l2_h264_encoder.cpp:98-100`) でも同じ `Decode()` が使われる。

再現条件は、V4L2 M2M デコーダの `src_buffers_` に割り当てられた長さを超える符号化フレームを入力することである。大きな H.264 キーフレームや高解像度の MJPEG フレームで発生しうる。`memcpy()` が MMAP 領域の境界を越えて書き込むと、隣接メモリの破壊や SIGSEGV の原因になる。

## 設計方針

`memcpy()` の前に、対象プレーンの長さと入力サイズを検証する。

- `size < 0` または `static_cast<size_t>(size) > buffer.planes[0].length` の場合はエラーログを出力し、`WEBRTC_VIDEO_CODEC_ERROR` を返す
- `size > 0 && data == nullptr` の場合もエラーとして扱う
- 検証に失敗した場合は `memcpy()` と `VIDIOC_QBUF` を行わない。あわせて、`PopAvailableBufferIndex()` で取得済みのインデックスを利用可能バッファへ戻す公開メソッドを `V4L2Runner` に追加するか、`Enqueue()` 失敗時と同様に再利用可能へ戻す
- 呼び出し元で `input_image.size()` を `size_t` のまま渡せるようにするか、`Decode()` の引数を `size_t` にして `INT_MAX` 超えを扱えるようにする。既存の公開 API 変更が避けられない場合は、`int` の範囲を超えた時点で明示的にエラーを返す
- 正常なサイズの入力では既存の処理フローを変更しない

## 完了条件

- `size <= buffer.planes[0].length` を満たす入力だけが `memcpy()` されること
- バッファ長を超える入力で MMAP 領域外へ書き込まず、`WEBRTC_VIDEO_CODEC_ERROR` が返ること
- `size < 0` や `size` の `int` 変換オーバーフローでも巨大な `memcpy()` が発生しないこと
- 正常な H.264 / MJPEG フレームのデコードに回帰がないこと
