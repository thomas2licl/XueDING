#!/usr/bin/env python3
# NVS 分区 dump 离线解析工具（host 侧调试工具，不入固件；2026-12-02 逆向自 IDF nvs_types.hpp/nvs_page.hpp）
# 用法：
#   1) 读出分区实物（端口按需替换；0x9000/0x6000 = 本工程 partitions.csv 的 nvs 分区）：
#      python -m esptool --port COM9 --chip esp32s3 read_flash 0x9000 0x6000 build/nvs_dump.bin
#   2) 解析（默认读 build/nvs_dump.bin）：
#      python tools/nvs_scan.py [dump.bin]
# 条目格式（权威出处 esp-idf/components/nvs_flash/src/nvs_types.hpp class Item，本工程 IDF v5.5.4 实测互证）：
#   [0]=nsIndex [1]=ItemType [2]=span [3]=chunkIndex [4:8]=crc32 [8:24]=key(最长15字符) [24:32]=值区
#   blob_idx(0x48)  值区 = dataSize(u32) + chunkCount(u8) + chunkStart(VerOffset:0x00/0x80 写一次交替一次) + reserved
#   blob_data(0x42) 首条值区 = dataSize(u16) + reserved(u16) + dataCrc32；实际数据占 (span-1) 个完整 32B 条目
#   命名空间定义条目：nsIndex=0，key=命名空间名，u8 值=分配到的索引
# 页结构：32B 页头(前4B魔数/4-7页序号) + 32B 条目状态位图 + 126 条 x 32B；写入顺序按页序号递增

import re
import struct
import sys

# 只保留形如真 NVS 键的名字（字母/数字/点/下划线/连字符，且须含字母或点），
# 其余视为跨条目数据残余滤掉
KEY_RE = re.compile(r'[a-zA-Z0-9][a-zA-Z0-9._-]{0,14}')

TYPE = {0x01: 'u8', 0x11: 'i8', 0x02: 'u16', 0x12: 'i16', 0x04: 'u32', 0x14: 'i32',
        0x08: 'u64', 0x18: 'i64', 0x21: 'sz', 0x41: 'blob', 0x42: 'blob_data', 0x48: 'blob_idx'}
FIXED_SIZE = {'u8': 1, 'i8': 1, 'u16': 2, 'i16': 2, 'u32': 4, 'i32': 4, 'u64': 8, 'i64': 8}

# 条目状态位图：页头之后 32B，每条目 2 bit、低位在前，共 126 条。
# 0b10=Written(有效) / 0b00=Erased / 0b11=Empty
# 出处 esp-idf/components/nvs_flash/nvs_partition_tool/nvs_parser.py + nvs_constants.h


def entry_states(pg):
    st = []
    for c in pg[32:64]:
        for shift in (0, 2, 4, 6):
            st.append((c >> shift) & 3)
    return st[:126]


def scan(path):
    f = open(path, 'rb').read()
    pages = []
    for p in range(len(f) // 4096):
        pg = f[p * 4096:(p + 1) * 4096]
        if pg[0:4] == b'\xff' * 4:
            continue  # 从未使用过的空页
        seq = struct.unpack('<I', pg[4:8])[0]
        pages.append((seq, p, pg))
    pages.sort()  # 页序号 = 写入先后

    ns_map = {}
    latest = {}
    for seq, p, pg in pages:
        states = entry_states(pg)
        for e in range(126):
            ent = pg[64 + e * 32:96 + e * 32]
            if ent.count(0xFF) == 32:
                continue
            if states[e] != 0b10:
                continue  # Empty / Erased / Invalid → 非当前有效键
            ns, dt = ent[0], ent[1]
            t = TYPE.get(dt)
            if t is None:
                continue  # 类型字节非法 → 跨条目数据残余，跳过
            key = ent[8:24].split(b'\x00')[0]
            try:
                ks = key.decode('ascii')
            except UnicodeDecodeError:
                continue
            if not ks:
                continue
            if not KEY_RE.fullmatch(ks) or not any(c.isalpha() or c == '.' for c in ks):
                continue  # 键形不像 NVS 键 → 跨条目数据残余
            if ns == 0:
                ns_map[ent[24]] = ks
                continue
            if t == 'blob_idx':
                size, = struct.unpack('<I', ent[24:28])
                desc = 'size=%dB chunks=%d ver=%#04x' % (size, ent[28], ent[29])
            elif t in ('blob', 'blob_data', 'sz'):
                size, = struct.unpack('<H', ent[24:26])
                desc = 'data=%dB span=%d ci=%#04x' % (size, ent[2], ent[3])
            else:
                n = FIXED_SIZE[t]
                desc = 'val=%d' % int.from_bytes(ent[24:24 + n], 'little')
            latest.setdefault((ns, ks), {})[t] = (p, e, desc)

    print('pages(write order):', ', '.join('p%d(seq=%d)' % (p, s) for s, p, _ in pages))
    print('namespaces:', ', '.join('%s=%d' % (v, k) for k, v in sorted(ns_map.items(), key=lambda kv: kv[1])))
    print()
    for (ns, ks) in sorted(latest, key=lambda x: (x[0], x[1])):
        parts = []
        for t in sorted(latest[(ns, ks)]):
            p, e, desc = latest[(ns, ks)][t]
            parts.append('%s(p%d e%d %s)' % (t, p, e, desc))
        print('ns=%d(%-13s) key=%-15s %s' % (ns, ns_map.get(ns, '?'), ks, ' | '.join(parts)))


if __name__ == '__main__':
    scan(sys.argv[1] if len(sys.argv) > 1 else 'build/nvs_dump.bin')
