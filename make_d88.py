#!/usr/bin/env python3
"""
MZ-2500用 D88ディスクイメージ生成ツール
BINファイルをブート可能なD88フォーマットに変換する

使用方法:
    python make_d88.py <name>

    <name>.bin を読み込み、<name>.d88 を生成する
"""

import sys
import os
import struct


# --- 定数 ---
PROTECTED   = 0x00
TYPE_2DD    = 0x10
TRACK_COUNT  = 80 * 2       # 160トラック
SECTOR_COUNT = 16
OFFSET_COUNT = 164

ADDRESS     = 0x8000
BLOCK_COUNT = 2             # 16KB

PAGES = bytes([0, 1, 2, 3, 4, 5, 0x39, 0x38])


# ============================================================
# Sector クラス
# ============================================================
class Sector:
    MAX_SIZE   = 256
    SIZE_TYPE  = 0x01
    DENSITY    = 0x00
    TOTAL_SIZE = 16 + MAX_SIZE  # ヘッダ16バイト + データ256バイト

    def __init__(self, track_number: int, index: int):
        self.track_number  = track_number // 2
        self.side_number   = track_number % 2
        self.sector_number = index + 1
        self._bytes: list[int] = []

    # ---- データ追加メソッド ----

    def add_bytes(self, bs: bytes | list[int]) -> None:
        self._bytes.extend(bs)

    def add_byte(self, b: int) -> None:
        self._bytes.append(b & 0xFF)

    def add_word(self, value: int) -> None:
        """リトルエンディアン16bit"""
        self.add_byte(value & 0xFF)
        self.add_byte((value >> 8) & 0xFF)

    def add_string(self, s: str, size: int) -> None:
        encoded = s.upper().encode('ascii')
        i = 0
        for b in encoded:
            if i >= size:
                break
            self.add_byte(b)
            i += 1
        while i < size:
            self.add_byte(0)
            i += 1

    # ---- シリアライズ ----

    def write(self, stream) -> None:
        # データをXOR 0xFFで反転
        xored = bytes(b ^ 0xFF for b in self._bytes)

        # セクタヘッダ (16バイト)
        stream.write(bytes([
            self.track_number  & 0xFF,
            self.side_number   & 0xFF,
            self.sector_number & 0xFF,
            self.SIZE_TYPE,
        ]))
        # sector count (LE 16bit)
        stream.write(struct.pack('<H', SECTOR_COUNT))
        stream.write(bytes([self.DENSITY]))
        # reserved: 1+1+5 = 7バイト
        stream.write(bytes(7))
        # data size (LE 16bit)
        stream.write(struct.pack('<H', self.MAX_SIZE))

        # データ本体
        stream.write(xored)
        # パディング
        padding = self.MAX_SIZE - len(self._bytes)
        stream.write(bytes([0xFF] * padding)  )


# ============================================================
# Track クラス
# ============================================================
class Track:
    TOTAL_SIZE = Sector.TOTAL_SIZE * SECTOR_COUNT

    def __init__(self, track_number: int):
        self.sectors = [Sector(track_number, i) for i in range(SECTOR_COUNT)]

    def write(self, stream) -> None:
        for sector in self.sectors:
            sector.write(stream)


# ============================================================
# ヘルパー関数
# ============================================================
def write_string(stream, s: str, size: int) -> None:
    encoded = s.upper().encode('ascii')
    i = 0
    for b in encoded:
        if i >= size:
            break
        stream.write(bytes([b]))
        i += 1
    while i < size:
        stream.write(b'\x00')
        i += 1


def write_repeat(stream, value: int, size: int) -> None:
    stream.write(bytes([value & 0xFF] * size))


def write_word(stream, value: int) -> None:
    stream.write(struct.pack('<H', value & 0xFFFF))


def write_dword(stream, value: int) -> None:
    stream.write(struct.pack('<I', value & 0xFFFFFFFF))


# ============================================================
# ディスクイメージ構築
# ============================================================
def total_size(tracks) -> int:
    return 0x20 + 4 * OFFSET_COUNT + Track.TOTAL_SIZE * TRACK_COUNT


def build_first_sector(tracks, name: str) -> None:
    """トラック1のセクタ0にIPLエントリを書き込む"""
    sector = tracks[1].sectors[0]
    sector.add_byte(1)
    sector.add_string("IPLPRO", 6)
    sector.add_string(name, 16)
    sector.add_byte(0x0D)
    sector.add_word(ADDRESS)

    for _ in range(4):
        sector.add_byte(0)

    sector.add_word(1 * SECTOR_COUNT + 0)

    for i in range(BLOCK_COUNT):
        sector.add_byte((ADDRESS // 0x2000 + i) & 0xFF)
    for _ in range(16 - BLOCK_COUNT):
        sector.add_byte(0xFF)

    sector.add_bytes(PAGES)


def read_program(tracks, name: str) -> None:
    """BINファイルを読み込み、トラック/セクタに配置する"""
    bin_path = name + ".bin"
    if not os.path.exists(bin_path):
        raise FileNotFoundError(f"BINファイルが見つかりません: {bin_path}")

    with open(bin_path, 'rb') as f:
        track_number = 0
        sector_index = 0

        while True:
            data = f.read(Sector.MAX_SIZE)
            if not data:
                break

            tracks[track_number].sectors[sector_index].add_bytes(data)
            sector_index += 1

            if sector_index >= SECTOR_COUNT:
                # C#版と同じトラック進行ロジック
                if (track_number % 2) == 0:
                    track_number += 3
                else:
                    track_number -= 1
                sector_index = 0


def write_d88(tracks, name: str) -> None:
    """D88ファイルを書き出す"""
    out_path = name + ".d88"
    size = total_size(tracks)

    with open(out_path, 'wb') as stream:
        # ---- ヘッダ (0x20バイト) ----
        write_string(stream, name, 17)  # ディスク名 17バイト
        write_repeat(stream, 0, 9)      # reserved 9バイト
        stream.write(bytes([PROTECTED]))
        stream.write(bytes([TYPE_2DD]))
        write_dword(stream, size)       # ファイルサイズ

        # ---- トラックオフセットテーブル (4 * OFFSET_COUNT バイト) ----
        position = 0x20 + 4 * OFFSET_COUNT
        for i in range(TRACK_COUNT):
            write_dword(stream, position)
            position += Track.TOTAL_SIZE
        for _ in range(OFFSET_COUNT - TRACK_COUNT):
            write_dword(stream, 0)

        # ---- トラックデータ ----
        for track in tracks:
            track.write(stream)

    print(f"生成完了: {out_path}  ({size} bytes)")


# ============================================================
# エントリポイント
# ============================================================
def main():
    if len(sys.argv) < 2:
        print("使用方法: python make_d88.py <name>")
        print("  <name>.bin を読み込み <name>.d88 を生成します")
        sys.exit(1)

    name = sys.argv[1]

    # トラック配列を初期化
    tracks = [Track(i) for i in range(TRACK_COUNT)]

    # IPLセクタ構築
    build_first_sector(tracks, name)

    # BINファイル読み込み
    read_program(tracks, name)

    # D88ファイル書き出し
    write_d88(tracks, name)


if __name__ == "__main__":
    main()
