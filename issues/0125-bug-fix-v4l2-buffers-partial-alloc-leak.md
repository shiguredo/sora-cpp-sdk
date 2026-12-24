# V4L2Buffers::Allocate の途中失敗時に MMAP / DMA-BUF がリークする

- Created: 2026-12-21
- Completed: {YYYY-MM-DD}
- Branch: feature/fix-v4l2-buffers-partial-alloc-leak
- Polished: 2026-12-21

## 目的

`src/hwenc_v4l2/v4l2_buffers.cpp` の `V4L2Buffers::Allocate()` で、複数プレーンのバッファ確保が途中で失敗した場合に、すでに `mmap()` または `VIDIOC_EXPBUF` に成功したプレーンのマッピング・fd を解放する。

## 現状

`V4L2Buffers::Allocate()` はバッファごとに `Buffer buffer` をローカルに作り、各プレーンを `mmap()` または `VIDIOC_EXPBUF` で確保してから、全プレーン成功後に `buffers_[i] = buffer;` で保存している (`src/hwenc_v4l2/v4l2_buffers.cpp:51-83`):

```cpp
Buffer buffer;
buffer.n_planes = v4l2_buf.length;
for (size_t j = 0; j < buffer.n_planes; j++) {
  PlaneBuffer& plane = buffer.planes[j];
  if (!export_dmafds) {
    plane.start =
        mmap(0, v4l2_buf.m.planes[j].length, PROT_READ | PROT_WRITE,
             MAP_SHARED, fd, v4l2_buf.m.planes[j].m.mem_offset);
    if (plane.start == MAP_FAILED) {
      ...
      return WEBRTC_VIDEO_CODEC_ERROR;
    }
    plane.length = v4l2_buf.m.planes[j].length;
  } else {
    v4l2_exportbuffer expbuf = {};
    ...
    if (ioctl(fd, VIDIOC_EXPBUF, &expbuf) < 0) {
      ...
      return WEBRTC_VIDEO_CODEC_ERROR;
    }
    plane.fd = expbuf.fd;
  }
  plane.sizeimage = format->fmt.pix_mp.plane_fmt[j].sizeimage;
  plane.bytesperline = format->fmt.pix_mp.plane_fmt[j].bytesperline;
}
buffers_[i] = buffer;
```

プレーン数が 2 以上の場合、j = 0 の `mmap()` / `VIDIOC_EXPBUF` に成功した後で j >= 1 が失敗すると、`return` の時点でローカル変数 `buffer` が破棄され、`buffers_[i]` にはまだ代入されていない。このため、j = 0 のマッピングまたは DMA-BUF fd は `Deallocate()` (`v4l2_buffers.cpp:93-124`) からもデストラクタからも参照されず、解放されない。

また、`fd_` / `type_` / `memory_` は全ループ成功後の 85-88 行目でしか設定されないため、途中失敗でオブジェクトが破棄されても `Deallocate()` の `if (fd_ != 0)` が偽になり、`VIDIOC_REQBUFS` (`count = 0`) によるカーネル側バッファの解放も行われない。

再現条件は、複数プレーン形式 (例: V4L2 M2M の NV12 など) のバッファ割り当て中に、2 プレーン目以降の `mmap()` または `VIDIOC_EXPBUF` が失敗することである。部分的なメモリ・fd・カーネルバッファのリークが発生する。

## 設計方針

バッファ 1 個分の確保に失敗した場合のクリーンアップを、`Allocate()` のエラーパスで必ず実行する。

- ローカルの `buffer` に設定済みの全プレーンについて、`plane.start != nullptr` なら `munmap(plane.start, plane.length)` を、`plane.fd >= 0` なら `close(plane.fd)` を実行する
- `PlaneBuffer::fd` の未初期化値を 0 ではなく `-1` にし、fd 0 が正当な値である場合にも `Deallocate()` が close できるようにする
- 途中失敗時は `buffers_.clear()` と `VIDIOC_REQBUFS` (`count = 0`) を含む既存の `Deallocate()` と同じ解放処理へ集約するか、`fd_` / `type_` / `memory_` をループ前に設定して `Deallocate()` が確実に動作するようにする
- 正常に全プレーンを確保できた場合だけ `buffers_[i] = std::move(buffer)` で保存する
- 既存の `Deallocate()` と二重解放にならないよう、ローカルバッファのクリーンアップと `buffers_` のクリーンアップの責務を分ける

## 完了条件

- 任意のプレーンの `mmap()` / `VIDIOC_EXPBUF` が失敗した場合に、それ以前に確保した全マッピングと fd が解放されること
- 途中失敗時に `VIDIOC_REQBUFS` (`count = 0`) が発行され、カーネル側のバッファも解放されること
- 失敗後に `V4L2Buffers` が破棄されても二重 `munmap` / `close` が発生しないこと
- 複数プレーン形式の正常な割り当て・解放に回帰がないこと
