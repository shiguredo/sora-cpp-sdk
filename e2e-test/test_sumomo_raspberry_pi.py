"""Sumomo の Raspberry Pi E2E テスト

Raspberry Pi の V4L2 M2M を使用した H264 のテスト
"""

import os
import time
from typing import Any

import pytest

from helper import (
    get_codec,
    get_outbound_rtp,
    get_simulcast_outbound_rtp,
    get_transport,
    wait_for_outbound_rtp_frame_size,
)
from sumomo import Sumomo

# Raspberry Pi 環境が有効でない場合はスキップし、フレーキー対策で retry する
pytestmark = [
    pytest.mark.skipif(
        not os.environ.get("RASPBERRY_PI"),
        reason="RASPBERRY_PI not set in environment",
    ),
    pytest.mark.flaky(retries=2, delay=5),
]


def _check_video_progress(s: Sumomo, rids: tuple[str | None, ...]) -> list[dict[str, Any]]:
    """同一の送信ストリームで、最初の送信後もエンコードと送信が続くことを確認する。"""
    # 入力バッファが枯渇しても、停止前に送信した分の累計値は正のまま残る。
    # 起動直後は一部の層がまだないため、未取得の統計を 0 として比較しない。
    deadline = time.monotonic() + 10
    initial: dict[str | None, dict[str, Any]] = {}
    while True:
        stats = s.get_stats()
        for rid in rids:
            stream = get_outbound_rtp(stats, "video", rid)
            if stream and stream.get("framesEncoded", 0) > 0 and stream.get("packetsSent", 0) > 0:
                initial.setdefault(rid, stream)
        # 最後の 1 秒は比較用の統計が更新されるまでの間隔に充てる。
        if len(initial) == len(rids) or deadline - time.monotonic() <= 1:
            break
        time.sleep(1)

    # 全層の初回送信を確認できたら、観測終了まで追加の問い合わせは不要。
    time.sleep(max(0, deadline - time.monotonic()))
    stats = s.get_stats()
    for rid in rids:
        label = rid or "単一映像"
        assert rid in initial, f"{label} の初回エンコードと送信を確認できませんでした"
        before = initial[rid]
        after = get_outbound_rtp(stats, "video", rid)
        assert after is not None, f"{label} の送信統計がなくなりました"
        assert after["ssrc"] == before["ssrc"], f"{label} の送信元が切り替わりました"
        encoded = after["framesEncoded"] - before["framesEncoded"]
        sent = after["packetsSent"] - before["packetsSent"]
        if encoded <= 0 or sent <= 0:
            # カメラ入力、符号化、送信のどこまで進んだかを再試行のログにも残す。
            # 映像ソースの統計が取得できない場合も、送信の検証結果は変えない。
            source = next(
                (
                    item
                    for item in stats
                    if item.get("type") == "media-source" and item.get("kind") == "video"
                ),
                {},
            )
            pytest.fail(
                f"{label} の映像が停滞しました: 入力 fps {source.get('framesPerSecond', '不明')}、"
                f"符号化フレーム数 {before['framesEncoded']} → {after['framesEncoded']}、"
                f"送信パケット数 {before['packetsSent']} → {after['packetsSent']}"
            )
    return stats


def test_connection_stats(sora_settings, free_port):
    """H264 での接続時の統計情報を確認（Raspberry Pi V4L2 M2M 使用）"""
    video_codec_type = "H264"
    expected_mime_type = "video/H264"
    expected_encoder_implementation = "V4L2M2M H264"

    with Sumomo(
        signaling_url=sora_settings.signaling_url,
        channel_id=sora_settings.channel_id,
        role="sendonly",
        metadata=sora_settings.metadata,
        http_port=free_port,
        audio=False,
        video=True,
        video_codec_type=video_codec_type,
        h264_encoder="raspi_v4l2m2m",
        fake_capture_device=False,
        use_libcamera=True,
        # ランナーが停止したときの状態を CI のログに残す
        log_level="info",
        initial_wait=10,
    ) as s:
        stats = _check_video_progress(s, (None,))
        assert stats is not None
        assert isinstance(stats, list)
        assert len(stats) > 0

        # 統計タイプの収集
        stat_types = {stat.get("type") for stat in stats if "type" in stat}

        # 重要な統計タイプが存在することを確認
        expected_types = {
            "peer-connection",
            "transport",
            "codec",
            "outbound-rtp",
        }
        for expected_type in expected_types:
            assert expected_type in stat_types

        # video codec を確認
        video_codec = get_codec(stats, expected_mime_type)
        assert video_codec is not None
        assert video_codec["clockRate"] == 90000

        # video の outbound-rtp を確認
        # frameWidth / frameHeight は最初のフレームをエンコードした後にしか
        # 現れないため、現れるまで待ってから確認する
        video_outbound_rtp = wait_for_outbound_rtp_frame_size(
            s.get_stats, "video", timeout=30, interval=0.5
        )
        assert video_outbound_rtp["packetsSent"] > 0
        assert video_outbound_rtp["bytesSent"] > 0
        assert video_outbound_rtp["framesEncoded"] > 0
        assert "frameWidth" in video_outbound_rtp
        assert "frameHeight" in video_outbound_rtp

        # エンコーダー実装が V4L2M2M H264 であることを確認
        assert "encoderImplementation" in video_outbound_rtp
        assert video_outbound_rtp["encoderImplementation"] == expected_encoder_implementation

        # transport を確認
        transport = get_transport(stats)
        assert transport is not None
        assert transport["dtlsState"] == "connected"


def test_simulcast(sora_settings, free_port):
    """サイマルキャスト接続時の統計情報を確認（Raspberry Pi V4L2 M2M 使用）"""
    video_codec_type = "H264"
    expected_mime_type = "video/H264"

    with Sumomo(
        signaling_url=sora_settings.signaling_url,
        channel_id=sora_settings.channel_id,
        role="sendonly",
        metadata=sora_settings.metadata,
        http_port=free_port,
        audio=False,
        video=True,
        video_codec_type=video_codec_type,
        h264_encoder="raspi_v4l2m2m",
        simulcast=True,
        resolution="960x540",  # 540p の解像度
        video_bit_rate=3000,  # ビットレート 3000
        fake_capture_device=False,
        use_libcamera=True,
        # ランナーが停止したときの状態を CI のログに残す
        log_level="info",
        initial_wait=10,
    ) as s:
        stats = _check_video_progress(s, ("r0", "r1", "r2"))
        assert stats is not None
        assert isinstance(stats, list)
        assert len(stats) > 0

        # 統計タイプの収集
        stat_types = {stat.get("type") for stat in stats if "type" in stat}

        # 重要な統計タイプが存在することを確認
        expected_types = {
            "peer-connection",
            "transport",
            "codec",
            "outbound-rtp",
        }
        for expected_type in expected_types:
            assert expected_type in stat_types

        # video codec を確認
        video_codec = get_codec(stats, expected_mime_type)
        assert video_codec is not None
        assert video_codec["clockRate"] == 90000

        # simulcast では video の outbound-rtp が 3 つ (r0, r1, r2) 存在することを確認
        outbound_rtp = get_simulcast_outbound_rtp(stats, "video")
        outbound_rtp_r0 = outbound_rtp["r0"]
        outbound_rtp_r1 = outbound_rtp["r1"]
        outbound_rtp_r2 = outbound_rtp["r2"]

        # r0 (低解像度) の検証
        assert outbound_rtp_r0["rid"] == "r0"
        assert outbound_rtp_r0["bytesSent"] > 0

        # encoder implementation を確認
        assert "encoderImplementation" in outbound_rtp_r0
        assert "SimulcastEncoderAdapter" in outbound_rtp_r0["encoderImplementation"]
        assert "V4L2M2M H264" in outbound_rtp_r0["encoderImplementation"]

        assert outbound_rtp_r0["frameWidth"] == 240
        assert outbound_rtp_r0["frameHeight"] == 128

        # r1 (中解像度) の検証
        assert outbound_rtp_r1["rid"] == "r1"
        assert outbound_rtp_r1["bytesSent"] > 0

        assert "encoderImplementation" in outbound_rtp_r1
        assert "SimulcastEncoderAdapter" in outbound_rtp_r1["encoderImplementation"]
        assert "V4L2M2M H264" in outbound_rtp_r1["encoderImplementation"]

        assert outbound_rtp_r1["frameWidth"] == 480
        assert outbound_rtp_r1["frameHeight"] == 256

        # r2 (高解像度) の検証
        assert outbound_rtp_r2["rid"] == "r2"
        assert outbound_rtp_r2["bytesSent"] > 0

        # encoder implementation を確認
        assert "encoderImplementation" in outbound_rtp_r2
        assert "SimulcastEncoderAdapter" in outbound_rtp_r2["encoderImplementation"]
        assert "V4L2M2M H264" in outbound_rtp_r2["encoderImplementation"]

        # r2 は最初のフレームのエンコードが遅れることがあるため、
        # frameWidth / frameHeight が現れるまで待ってから確認する
        outbound_rtp_r2 = wait_for_outbound_rtp_frame_size(
            s.get_stats, "video", timeout=30, interval=0.5, rid="r2"
        )
        assert outbound_rtp_r2["frameWidth"] == 960
        assert outbound_rtp_r2["frameHeight"] == 528

        # transport を確認
        transport = get_transport(stats)
        assert transport is not None
        assert transport["dtlsState"] == "connected"
