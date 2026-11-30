"""WebRTC 統計情報のユーティリティ関数"""

import time
from collections.abc import Callable
from typing import Any


def get_outbound_rtp(
    stats: list[dict[str, Any]], kind: str, rid: str | None = None
) -> dict[str, Any] | None:
    """outbound-rtp 統計情報を取得する

    rid を指定するとサイマルキャストの該当レイヤーだけを対象にする。
    """
    return next(
        (
            stat
            for stat in stats
            if stat.get("type") == "outbound-rtp"
            and stat.get("kind") == kind
            and (rid is None or stat.get("rid") == rid)
        ),
        None,
    )


def get_inbound_rtp(stats: list[dict[str, Any]], kind: str) -> dict[str, Any] | None:
    """inbound-rtp 統計情報を取得する"""
    return next(
        (stat for stat in stats if stat.get("type") == "inbound-rtp" and stat.get("kind") == kind),
        None,
    )


def get_codec(stats: list[dict[str, Any]], mime_type: str) -> dict[str, Any] | None:
    """codec 統計情報を取得する"""
    return next(
        (
            stat
            for stat in stats
            if stat.get("type") == "codec" and mime_type in stat.get("mimeType", "")
        ),
        None,
    )


def get_transport(stats: list[dict[str, Any]]) -> dict[str, Any] | None:
    """transport 統計情報を取得する"""
    return next((stat for stat in stats if stat.get("type") == "transport"), None)


def get_simulcast_outbound_rtp(stats: list[dict[str, Any]], kind: str) -> dict[str, dict[str, Any]]:
    """サイマルキャスト用の outbound-rtp 統計情報を rid をキーとした辞書で取得する"""
    outbound_rtp_stats = [
        stat for stat in stats if stat.get("type") == "outbound-rtp" and stat.get("kind") == kind
    ]
    return {stat.get("rid", ""): stat for stat in outbound_rtp_stats}


def wait_for_dtls_connected(
    get_stats: Callable[[], list[dict[str, Any]]], timeout: float, interval: float
) -> None:
    """DTLS が connected になるまで get_stats() をポーリングして待つ"""
    deadline = time.time() + timeout
    last_state = "unknown"
    while True:
        stats = get_stats()
        transport = get_transport(stats)
        if transport is not None:
            state = transport["dtlsState"]
            last_state = state
            if state == "connected":
                return
            if state in ("failed", "closed"):
                assert False, f"DTLS が {state} 状態で終了しました"
        # transport が None の場合は connecting 相当とみなしリトライ継続
        if time.time() >= deadline:
            break
        time.sleep(interval)
    assert False, f"DTLS 接続がタイムアウトしました (最後の状態: {last_state})"


def wait_for_outbound_rtp_frame_size(
    get_stats: Callable[[], list[dict[str, Any]]],
    kind: str,
    timeout: float,
    interval: float,
    rid: str | None = None,
) -> dict[str, Any]:
    """outbound-rtp に frameWidth / frameHeight が揃うまで get_stats() をポーリングして待つ

    outbound-rtp の frameWidth / frameHeight は最初のフレームをエンコードして
    送出した後にしか現れない。接続直後の統計には含まれないことがあるため、
    固定時間の待機ではなく実際に値が揃うまで待つ。
    rid を指定するとサイマルキャストの該当レイヤーだけを対象にする。
    """
    deadline = time.time() + timeout
    last_frame_size = "未取得"
    while True:
        stats = get_stats()
        outbound_rtp = get_outbound_rtp(stats, kind, rid)
        if outbound_rtp is not None:
            width = outbound_rtp.get("frameWidth")
            height = outbound_rtp.get("frameHeight")
            if width is not None and height is not None:
                return outbound_rtp
            last_frame_size = f"frameWidth={width}, frameHeight={height}"
        # outbound-rtp 自体がまだ無い場合も frameWidth 未取得としてリトライ継続
        if time.time() >= deadline:
            break
        time.sleep(interval)
    assert False, (
        f"outbound-rtp ({kind}) の frameWidth / frameHeight がタイムアウトしました"
        f" (最後の状態: {last_frame_size})"
    )
