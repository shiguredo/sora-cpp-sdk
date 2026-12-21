# MacCapturer::FindVideoDevice がカメラなし環境で空配列にアクセスしてクラッシュする

- Created: 2026-12-21
- Completed: {YYYY-MM-DD}
- Branch: feature/fix-mac-capturer-empty-device-crash
- Polished: 2026-12-21

## 目的

`src/mac/mac_capturer.mm` の `MacCapturer::FindVideoDevice()` が、利用可能なカメラが 0 台の環境で空の `NSArray` に `objectAtIndex:` を実行して例外落ちするのを防ぎ、呼び出し元が想定する `nullptr` を返すようにする。

## 現状

`MacCapturer::FindVideoDevice()` はデバイス未指定・`default`・`0` の場合に `capture_device_index = 0` を設定する (`src/mac/mac_capturer.mm:146-149`):

```objc
if (specifiedVideoDevice.empty() || specifiedVideoDevice == "default" ||
    specifiedVideoDevice == "0") {
  capture_device_index = 0;
}
```

その後、インデックスが有効であるかの確認をせずに新しい `captureDevices()` の結果から要素を取得する (`src/mac/mac_capturer.mm:179-185`):

```objc
if (capture_device_index != SIZE_T_MAX) {
  AVCaptureDevice* device =
      [captureDevices() objectAtIndex:capture_device_index];
  ...
  return device;
}
```

`captureDevices()` は `AVCaptureDeviceDiscoverySession` の `devices` を返す (`src/mac/mac_capturer.mm:101-120`) が、カメラが接続されていない環境では空の配列になる。上記の既定分岐では `capture_device_index = 0` のまま 181 行目へ進むため、空配列に対する `objectAtIndex:0` が `NSRangeException` を送出し、捕捉されない場合はプロセスが abort する。

また 181 行目で `captureDevices()` を再度呼び出しており、179 行目までの列挙結果とは別の配列を参照している。列挙後にカメラが取り外された場合、`capture_device_index` が新しい配列の範囲外になる可能性もある。

再現条件は、macOS でカメラを接続していない状態で `CreateCameraDeviceCapturer()` を `device_name` 未指定 (または `default` / `0`) で呼び出すことである。本来は `nullptr` を返して呼び出し元がエラー処理できるべきところで、クラッシュする。

## 設計方針

`captureDevices()` の結果を 1 回だけ取得し、要素数を確認してからインデックスアクセスを行う。

- `NSArray<AVCaptureDevice*>* devices = captureDevices();` をメソッド冒頭で取得し、`devices.count == 0` の場合はログを出して `nullptr` を返す
- デバイス選択の判定には同じ `devices` 配列を使い、`capture_device_index >= devices.count` の場合も `nullptr` を返す
- `objectAtIndex:` を呼ぶ前に `capture_device_index < devices.count` を確認する
- カメラが存在する正常な環境では、既存の番号・名前前方一致・uniqueID 完全一致の選択挙動を変更しない

## 完了条件

- カメラが 0 台の macOS 環境で `CreateCameraDeviceCapturer()` を既定デバイス指定で呼んでも例外・クラッシュせず、`nullptr` が返ること
- `captureDevices()` の列挙結果と要素取得で同じ配列を使い、インデックスが範囲内であることを保証すること
- カメラがある環境で既存のデバイス選択 (デフォルト、番号、名前前方一致、uniqueID 完全一致) に回帰がないこと
