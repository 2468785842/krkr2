"""创建不含外部游戏资源的 ZIP/ZIP64 回归语料。"""
from pathlib import Path
import sys
import zipfile
import tarfile
import io
import struct
import zlib

root = Path(sys.argv[1])
root.mkdir(parents=True, exist_ok=True)
with zipfile.ZipFile(root / 'mixed.zip', 'w') as archive:
    archive.writestr('DIR\\Stored.TXT', b'0123456789', compress_type=zipfile.ZIP_STORED)
    archive.writestr('日本語.txt', '中文と日本語'.encode('utf-8'))
    archive.writestr('deflated.txt', b'compressed-data-' * 64, compress_type=zipfile.ZIP_DEFLATED)
    archive.writestr('empty.bin', b'', compress_type=zipfile.ZIP_DEFLATED)
with zipfile.ZipFile(root / 'zip64.zip', 'w') as archive:
    with archive.open('zip64.bin', 'w', force_zip64=True) as entry:
        entry.write(b'zip64 local header')
(root / 'invalid.zip').write_bytes(b'not a zip file')
(root / 'truncated.zip').write_bytes((root / 'mixed.zip').read_bytes()[:30])
# ZipInfo 在 Windows 会规范化反斜线；按实际名称修改本地头和中央目录。
with zipfile.ZipFile(root / 'mixed.zip') as archive:
    original_name = archive.namelist()[0].encode('utf-8')
data = (root / 'mixed.zip').read_bytes()
assert data.count(original_name) == 2
(root / 'invalid-name.zip').write_bytes(data.replace(original_name, b'\xff' + original_name[1:]))
with tarfile.open(root / 'plain.tar', 'w', format=tarfile.USTAR_FORMAT) as archive:
    entry = tarfile.TarInfo('folder/readme.txt')
    entry.size = 10
    archive.addfile(entry, io.BytesIO(b'0123456789'))
(root / 'invalid-index.xp3').write_bytes(b'XP3\r\n \n\x1a\x8bg\x01' + struct.pack('<Q', 19) + b'\x00')


# --- 受保护条目（TVP_XP3_FILE_PROTECTED = 1 << 31）的 XP3 夹具 -------------
# 引擎的 B+ 方案要能区分「受保护且无解码器」的读，所以需要真实的索引位：
#   protected-plain.xp3  两条受保护条目，内容按明文存放（+1 more 形态）
#   protected-cipher.xp3 一条受保护条目，内容是明显非文本的密文
#   plain.xp3            一条未受保护条目（三模式下都不应产生新日志）
XP3_PROTECTED = 1 << 31
XP3_MAGIC = b'XP3\r\n \n\x1a\x8bg\x01'


def xp3_entry(name, body, stored=None, flags=0):
    """一条 XP3 File 条目：info/segm/adlr 三个子块（adlr 是引擎里的 cn_adlr）。"""
    stored = body if stored is None else stored
    units = name.encode('utf-16-le')
    info = struct.pack('<IQQH', flags, len(body), len(stored), len(units) // 2) + units
    # segm: flags(RAW=0) + start + orgSize + arcSize；start 在写文件时回填
    return {'info': info, 'org': len(body), 'arc': len(stored), 'body': body,
            'stored': stored, 'name': name}


def write_xp3(path, entries):
    """header + 内容区 + 索引；segm.start 指向内容区里的绝对偏移。"""
    offset = 11 + 8  # magic + index offset
    contents = bytearray()
    starts = []
    for entry in entries:
        starts.append(offset + len(contents))
        contents += entry['stored']
    index = bytearray()
    for entry, start in zip(entries, starts):
        segm = struct.pack('<IQQQ', 0, start, entry['org'], entry['arc'])
        # adlr 里是内容的 adler32（与 tools/xp3/smoke_test.py 的造档口径一致；
        # 引擎读路径只把它当 FileHash 用，不校验，但别留 0 让人以为被校验过）。
        aldr = struct.pack('<I', zlib.adler32(entry['body']))
        chunks = b''
        for name, payload in ((b'info', entry['info']), (b'segm', segm),
                              (b'adlr', aldr)):
            chunks += name + struct.pack('<Q', len(payload)) + payload
        index += b'File' + struct.pack('<Q', len(chunks)) + chunks
    index_offset = offset + len(contents)
    (root / path).write_bytes(XP3_MAGIC + struct.pack('<Q', index_offset) +
                              bytes(contents) + bytes([0]) +
                              struct.pack('<Q', len(index)) + bytes(index))


write_xp3('plain.xp3', [xp3_entry('plain.txt', b'plain-body')])
write_xp3('protected-plain.xp3', [
    xp3_entry('protected.txt', b'protected-plain-body',
              flags=XP3_PROTECTED),
    xp3_entry('protected2.txt', b'protected-second-body',
              flags=XP3_PROTECTED),
])
_CIPHER = bytes([0x9f, 0x3a, 0x00, 0xc4, 0x7e, 0x11, 0x8b, 0x52,
                 0xdb, 0x30, 0xa6, 0x0f, 0x64, 0xc9, 0x27, 0x1d])
write_xp3('protected-cipher.xp3', [
    xp3_entry('cipher.bin', _CIPHER, flags=XP3_PROTECTED),
])

(root / 'ready.stamp').write_text('ready\n')


