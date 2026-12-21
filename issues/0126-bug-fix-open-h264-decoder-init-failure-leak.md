# OpenH264 デコーダの Initialize 失敗時に ISVCDecoder がリークする

- Created: 2026-12-21
- Completed: {YYYY-MM-DD}
- Branch: feature/fix-open-h264-decoder-init-failure-leak
- Polished: 2026-12-21

## 目的

`src/open_h264_video_decoder.cpp` の `OpenH264VideoDecoder::Configure()` で、`WelsCreateDecoder()` に成功した後に `ISVCDecoder::Initialize()` が失敗した場合、生成済みの `ISVCDecoder` を破棄してリークを防ぐ。

## 現状

`OpenH264VideoDecoder::Configure()` はローカル変数 `decoder` にデコーダを生成するが、`Initialize()` が失敗した場合に `Release()` だけを呼んで早期 return する (`src/open_h264_video_decoder.cpp:130-145`):

```cpp
ISVCDecoder* decoder = nullptr;
int r = create_decoder_(&decoder);
if (r != 0) {
  RTC_LOG(LS_ERROR) << "Failed to WelsCreateDecoder: r=" << r;
  Release();
  return false;
}

SDecodingParam param = {};
r = decoder->Initialize(&param);
if (r != 0) {
  RTC_LOG(LS_ERROR) << "Failed to ISVCDecoder::Initialize: r=" << r;
  Release();
  return false;
}
decoder_ = decoder;
```

`Release()` はメンバ `decoder_` だけを破棄する (`src/open_h264_video_decoder.cpp:149-163`):

```cpp
if (decoder_ != nullptr) {
  decoder_->Uninitialize();
  destroy_decoder_(decoder_);
  decoder_ = nullptr;
}
```

`Configure()` の先頭で `Release()` が呼ばれており、`Initialize()` 失敗時点では `decoder_` は引き続き `nullptr` である。そのため `Release()` はローカル変数 `decoder` を破棄せず、`WelsCreateDecoder()` が確保した `ISVCDecoder` インスタンスと内部リソースがそのままリークする。`Release()` は続けて `dlclose()` するため、その後に `destroy_decoder_(decoder)` を呼ぶこともできない。

再現条件は、OpenH264 ライブラリのロードと `WelsCreateDecoder()` に成功した後、`Initialize()` がエラーを返すことである。デコーダ生成がリトライされるたびに `ISVCDecoder` がリークし、長時間の再初期化やエラー多発時にメモリ使用量が増加する。

## 設計方針

`Initialize()` の失敗分岐で、`Release()` を呼ぶ前に生成済みのローカル `decoder` を破棄する。

- `destroy_decoder_(decoder)` を呼んで `ISVCDecoder` を解放してから `Release()` を呼び、`openh264_handle_` の `dlclose()` / `FreeLibrary()` を行う
- `Initialize()` が失敗した直後に `Uninitialize()` を呼ぶ必要があるかは OpenH264 の仕様を確認し、不要または失敗しても無視できる場合は `destroy_decoder_(decoder)` のみとする
- `decoder_` へ代入する前に失敗しても、ローカル `decoder` の破棄が保証される構造にする (例: ローカルで `std::unique_ptr` とカスタムデリータを持つ、または失敗時に明示的に破棄する)
- 正常に `Initialize()` と `decoder_ = decoder` が完了した場合の挙動は変更しない

## 完了条件

- `ISVCDecoder::Initialize()` が失敗した場合に、`destroy_decoder_(decoder)` が 1 回呼ばれること
- `destroy_decoder_` の呼び出しが `openh264_handle_` を閉じる `Release()` より前に行われること
- 失敗後に `decoder_` が `nullptr` のままであり、次回 `Configure()` が正常に動作すること
- 再初期化を繰り返しても 1 回の失敗ごとに `ISVCDecoder` がリークしないこと
- `Initialize()` 成功時のデコード動作に回帰がないこと
