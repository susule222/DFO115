"""Read-only 115US distribution evidence. pefile is optional (PE import details)."""
import argparse
import collections
import hashlib
import json
import mmap
import os
from pathlib import Path, PureWindowsPath
import re
import struct
import xml.etree.ElementTree as ET


def sha(p):
    with p.open('rb') as f:
        return hashlib.file_digest(f, 'sha256').hexdigest()


def prefix(p, n=32):
    with p.open('rb') as f:
        return f.read(n)


def emit(path, value):
    path.write_text(json.dumps(value, indent=2, ensure_ascii=False) + '\n', encoding='utf-8')


def scan_manifest(p):
    b = p.read_bytes()
    if len(b) < 60 or b[32:36] != b'LST\0':
        raise ValueError('LST header expected at 32')
    if hashlib.sha256(b[32:]).digest() != b[:32]:
        raise ValueError('manifest header digest mismatch')
    off = 48
    entries = {}
    def u32():
        nonlocal off
        if off + 4 > len(b):
            raise ValueError(f'truncated LST at {off}')
        n, = struct.unpack_from('<I', b, off)
        off += 4
        return n

    def read_name():
        nonlocal off
        n = u32()
        if not 1 < n <= 32768 or off + n > len(b) or b[off + n - 1] != 0:
            raise ValueError(f'bad LST name at {off}')
        name_raw = b[off:off + n - 1]
        off += n
        try:
            name = name_raw.decode('utf-8')
        except UnicodeDecodeError:
            name = name_raw.decode('cp949')
        win = PureWindowsPath(name)
        if win.drive or win.root or any(x in name for x in ':\0/\\') or name in ('.','..'):
            raise ValueError(f'unsafe inventory path at {off}')
        return name

    def directory(prefix, depth):
        nonlocal off
        if depth > 32:
            raise ValueError('LST nesting too deep')
        count = u32()
        if count > (len(b) - off) // 49:
            raise ValueError(f'invalid LST file count at {off}')
        for _ in range(count):
            name = prefix + read_name()
            rawsize, packedsize, digest_size = u32(),u32(),u32()
            key = name.casefold()
            if digest_size != 32 or off+32 > len(b) or key in entries:
                raise ValueError(f'invalid/duplicate LST record at {off}')
            entries[key] = dict(path=name, bytes=rawsize, packed_bytes=packedsize,
                                sha256=b[off:off+32].hex())
            off += 32
        count = u32()
        if count > (len(b) - off) // 13:
            raise ValueError(f'invalid LST directory count at {off}')
        for _ in range(count):
            directory(prefix + read_name() + '/', depth + 1)
    directory('', 0)
    if b[off:] != b'\0' * 4:
        raise ValueError(f'unexpected LST trailer at {off}')
    return entries


def disk_files(root):
    out = {}
    for base, dirs, files in os.walk(root, followlinks=False):
        dirs[:] = [d for d in dirs if not (Path(base) / d).is_symlink()
                   and not os.path.isjunction(Path(base) / d)]
        for name in files:
            p = Path(base) / name
            if p.is_symlink():
                continue
            rel = p.relative_to(root).as_posix()
            if rel.casefold() in out:
                raise ValueError(f'duplicate disk path: {rel}')
            out[rel.casefold()] = (rel, p, p.stat().st_size)
    return out


def npk_index(p, size):
    with p.open('rb') as f:
        head = f.read(20)
        if len(head) != 20 or head[:16] != b'NeoplePack_Bill\0':
            return {'status': 'unknown_magic', 'magic_hex': head[:16].hex()}
        count, = struct.unpack_from('<I', head, 16)
        end = 20 + count * 264
        if count > 300_000 or end > size:
            return {'status': 'index_out_of_bounds', 'members': count}
        index = f.read(count * 264)
    if len(index) + 20 != end:
        return {'status': 'short_index', 'members': count}
    bounds = []
    for i in range(count):
        off, length = struct.unpack_from('<II', index, i * 264)
        if off < end or off + length > size:
            return {'status': 'member_out_of_bounds', 'members': count, 'first_bad_index': i}
        bounds.append((off, length))
    ordered = sorted(set(bounds))
    overlap = False
    previous_end = 0
    for off, length in ordered:
        if length:
            overlap |= off < previous_end
            previous_end = max(previous_end, off + length)
    return {'status': 'bounded_index', 'members': count, 'index_end': end,
            'first_payload': ordered[0][0] if ordered else None,
            'duplicate_ranges': len(bounds)-len(ordered), 'nonidentical_overlap': overlap}


def pe(path):
    try:
        import pefile
    except ImportError:
        return {'status': 'pefile not installed'}
    exe = pefile.PE(str(path), fast_load=True)
    try:
        exe.parse_data_directories(directories=[0, 1, 2, 13])
        version = getattr(exe, 'VS_FIXEDFILEINFO', [])
        ver = None
        if version:
            v = version[0]
            ver = '.'.join(map(str, (v.FileVersionMS >> 16, v.FileVersionMS & 65535,
                                     v.FileVersionLS >> 16, v.FileVersionLS & 65535)))
        def libs(key):
            return [e.dll.decode('ascii', 'replace') for e in getattr(exe, key, [])]
        return {'machine': f'0x{exe.FILE_HEADER.Machine:04x}', 'version':ver,
                'coff_timestamp': exe.FILE_HEADER.TimeDateStamp,
                'entry_rva': exe.OPTIONAL_HEADER.AddressOfEntryPoint,
                'sections': [{'name': s.Name.rstrip(b'\0').decode('ascii', 'replace'),
                              'rva': s.VirtualAddress, 'raw_offset': s.PointerToRawData,
                              'raw_size': s.SizeOfRawData} for s in exe.sections],
                'imports':libs('DIRECTORY_ENTRY_IMPORT'),
                'delay_imports':libs('DIRECTORY_ENTRY_DELAY_IMPORT')}
    finally:
        exe.close()


def varint(b, p, end):
    x = 0
    for i in range(10):
        if p == end:
            raise ValueError('truncated protobuf varint')
        t = b[p]
        if i == 9 and t > 1:
            raise ValueError('protobuf varint overflow')
        p += 1
        x |= (t & 127) << (i * 7)
        if t < 128:
            return x, p
    raise ValueError('protobuf varint overflow')


def field(b, p, end):
    t, p = varint(b, p, end)
    num, wire = t >> 3, t & 7
    if not num:
        raise ValueError('protobuf field zero')
    if wire == 0:
        value, p = varint(b, p, end)
        return num, wire, value, p
    if wire == 2:
        n, p = varint(b, p, end)
    elif wire in (1, 5):
        n = (8 if wire == 1 else 4)
    else:
        raise ValueError('unsupported protobuf wire type')
    if p + n > end:
        raise ValueError('protobuf field exceeds buffer')
    return num, wire, b[p:p+n], p+n


def group(b):
    out = collections.defaultdict(list)
    pos = 0
    while pos < len(b):
        num, _, value, pos = field(b, pos, len(b))
        out[num].append(value)
    return out


def first(g, i, default=b''):
    return (g.get(i) or [default])[0]


def txt(b):
    return b.decode('ascii')


def describe_enum(b):
    g = group(b)
    return {'name': txt(first(g, 1)), 'values': [
        {'name': txt(first(v, 1)), 'number': first(v, 2, 0)}
        for v in map(group, g[2])
    ]}


def describe_message(b):
    g = group(b)
    return {'name': txt(first(g, 1)), 'fields': [
        {'name': txt(first(v, 1)), 'number': first(v, 3, 0), 'label': first(v, 4, 0),
         'type': first(v, 5, 0), 'type_name': txt(first(v, 6))}
        for v in map(group, g[2])
    ], 'nested': [describe_message(x) for x in g[3]],
        'enums': [describe_enum(x) for x in g[4]]}


DESCRIPTOR_NAME = re.compile(rb'\x0a([\x06-\x7f])([a-zA-Z0-9_./-]{1,122}\.proto)\x12')


def browser_descriptor_names(path):
    hits = set()
    with path.open('rb') as f, mmap.mmap(f.fileno(), 0, access=mmap.ACCESS_READ) as image:
        for m in DESCRIPTOR_NAME.finditer(image):
            if m[1][0] != len(m[2]) or b'/perfetto/' not in m[2]:
                continue
            _, wire, package, _ = field(image, m.end()-1, len(image))
            if wire == 2 and re.fullmatch(rb'perfetto\.protos[\w.]*', package):
                hits.add(txt(m[2]))
    return sorted(hits)


def descriptors(exe, output):
    # Serialized protobuf descriptor candidates, not observed game packets.
    expected = {'RelayPackets.proto': 'DNFPB.relay', 'streaming.proto': 'streaming',
                'streaming_common.proto': 'streaming_common', 'dnf_error.proto': 'DNFPB.Errors',
                'google/protobuf/descriptor.proto': 'google.protobuf'}
    out = []
    with exe.open('rb') as f, mmap.mmap(f.fileno(), 0, access=mmap.ACCESS_READ) as image:
        for m in DESCRIPTOR_NAME.finditer(image):
            name = txt(m[2])
            if m[1][0] != len(m[2]):
                continue
            offset = m.start()
            limit = min(offset + 512 * 1024, len(image))
            _, _, _, pos = field(image, offset, limit)
            _, _, package_raw, pos = field(image, pos, limit)
            if not isinstance(package_raw, bytes):
                continue
            if name not in expected or package_raw != expected[name].encode('ascii'):
                continue
            while pos < limit and image[pos] in {26, 34, 42, 50, 58, 66, 74, 80, 88, 98, 112}:
                _, _, _, pos = field(image, pos, limit)
            if pos == limit or image[pos] != 0:
                raise ValueError(f'descriptor end not confirmed for {name}: 0x{pos:x}')
            raw = image[offset:pos]
            g = group(raw)
            short = name.split('/')[-1] + '.pb'
            (output / short).write_bytes(raw)
            messages = [describe_message(x) for x in g[4]]
            enums = [describe_enum(x) for x in g[5]]
            if any(not x['name'] for x in messages + enums):
                raise ValueError(f'invalid embedded descriptor: {name}')
            out.append({'name':name, 'package':expected[name], 'offset':offset, 'bytes':len(raw),
                        'sha256':hashlib.sha256(raw).hexdigest(), 'raw':short,
                        'dependencies':list(map(txt,g[3])), 'messages':messages, 'enums':enums})
    if {x['name'] for x in out} != set(expected) or len(out) != len(expected):
        raise ValueError('expected five unique client descriptors')
    return {'descriptors':out,
            'browser_perfetto_candidates': {'file':'libcef.dll',
                'names':browser_descriptor_names(exe.parent/'libcef.dll')}}


def audio_summary(root):
    result = {}
    for name in ('audio.xml','audiodata.xml'):
        path = root/name
        if path.stat().st_size > 32 * 1024**2:
            raise ValueError('audio metadata exceeds parser limit')
        top = ET.parse(path).getroot()
        tags = collections.Counter(i.tag for i in top.iter())
        result[name] = {'root':top.tag, 'root_entries':len(top), 'tags':dict(tags),
                        'entries_with_file_attribute':sum('FILE' in i.attrib for i in top.iter())}
    return result


def main():
    ap = argparse.ArgumentParser(description=__doc__)
    ap.add_argument('client', type=Path)
    ap.add_argument('--output', type=Path, required=True)
    ap.add_argument('--full-hash', action='store_true', help='verify every listed file body (>50 GiB read)')
    args = ap.parse_args()
    root = args.client.resolve(strict=True)
    output = args.output.resolve()
    if not root.is_dir() or output.is_relative_to(root):
        ap.error('client must be an expanded directory; output must be outside it')
    output.mkdir(parents=True, exist_ok=True)
    manifests = [root / name for name in ('package.lst', 'localpackage.lst')]
    entries = scan_manifest(manifests[0])
    disk = disk_files(root)
    keyfiles = ['DFO.exe', 'NeopleLauncher.exe', 'LauncherUpdator.exe', 'CEF.exe', 'libcef.dll',
                'NGClient64.aes', 'SecureEngineSDK64.dll', 'NPS.dll', 'MachineIdLib.dll',
                'Script.pvf', 'dstr.dat', 'version.inf', 'version.ini', 'package.lst', 'localpackage.lst']
    keys = {k.casefold() for k in keyfiles}
    scopes, extensions, npk, hash_mismatch = {}, {}, {}, []
    hashed = {}
    checked = 0
    for key, (rel, path, size) in disk.items():
        scope = rel.split('/')[0] if '/' in rel else '(root)'
        ext = path.suffix.casefold() or '(none)'
        for table, label in [(scopes,scope),(extensions,ext)]:
            item = table.setdefault(label, {'files':0, 'bytes':0})
            item['files'] += 1
            item['bytes'] += size
        if key in keys or args.full_hash and key in entries:
            digest = sha(path)
            if key in keys:
                hashed[rel] = {'bytes': size, 'sha256': digest}
            if key in entries:
                checked += 1
                if digest != entries[key]['sha256']:
                    hash_mismatch.append(rel)
        if ext == '.npk':
            npk[rel] = npk_index(path, size)
    mismatched = [r['path'] for key,r in entries.items() if key in disk and disk[key][2] != r['bytes']]
    missing = [r['path'] for key,r in entries.items() if key not in disk]
    extra = sorted(disk[key][0] for key in disk.keys() - entries.keys())
    emit(output/'file_list.json', [{'path':r, 'bytes':s, 'manifest':entries.get(k)}
                                  for k,(r,_,s) in sorted(disk.items())])
    emit(output/'npk_indices.json', npk)
    raw_formats = {}
    for name in ['Script.pvf','dstr.dat','sk.dat','version.inf','version.ini','launcher_setting.ini',
                 'ImagePacks2/NpkIndex.etc']:
        raw_formats[name] = {'bytes': (root/name).stat().st_size}
        if name != 'sk.dat':
            raw_formats[name]['prefix_hex'] = prefix(root/name).hex()
    samples = {}
    for folder in ('Replay','Video','Cef'):
        samples[folder] = [{'path':rel, 'bytes':size, 'prefix_hex':prefix(path,24).hex()}
                           for rel,path,size in sorted(disk.values()) if rel.startswith(folder+'/')][:3]
    report = {'root': str(root), 'kind':'expanded_directory', 'disk_files':len(disk),
          'disk_bytes':sum(s for _,_,s in disk.values()), 'directories':scopes,'extensions':extensions,
          'manifest_entries':len(entries), 'manifest_copies_identical':manifests[0].read_bytes()==manifests[1].read_bytes(),
          'manifest_length_correct':len(entries)-len(missing)-len(mismatched), 'missing':missing,
          'length_mismatch':mismatched,'extra':extra,'manifest_body_hashes_checked':checked,
          'manifest_body_hash_mismatch':hash_mismatch,'identity':hashed, 'formats':raw_formats, 'samples': samples,
          'audio':audio_summary(root),
          'npk': {'status':dict(collections.Counter(x['status'] for x in npk.values())),
                  'members':sum(x.get('members',0) for x in npk.values()),
                  'archives_with_duplicate_ranges':sum(x.get('duplicate_ranges',0)>0 for x in npk.values()),
                  'duplicate_ranges':sum(x.get('duplicate_ranges',0) for x in npk.values()),
                  'archives_with_nonidentical_overlap':sum(x.get('nonidentical_overlap',False) for x in npk.values())},
          'pe': {name:pe(root/name) for name in keyfiles[:9]}}
    emit(output/'inventory.json', report)
    proto = descriptors(root/'DFO.exe',output)
    emit(output/'schemas.json',proto)
    print(json.dumps({k:report[k] for k in ('disk_files','disk_bytes','manifest_entries','manifest_length_correct',
                                          'manifest_body_hashes_checked','manifest_body_hash_mismatch','npk')}))
    print('Embedded descriptors:', [(d['name'], hex(d['offset']), d['bytes']) for d in proto['descriptors']])


if __name__ == '__main__':
    main()
