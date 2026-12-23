"""Compare a captured AMD64 main image to its PE on disk. Writes aggregate counts only."""
import argparse
from bisect import bisect_right
from collections import Counter
import hashlib
import json
import mmap
from pathlib import Path
import struct

import numpy as np
import pefile


def require(ok, msg):
    if not ok:
        raise ValueError(msg)


def sha(p):
    with p.open("rb") as f:
        return hashlib.file_digest(f, "sha256").hexdigest()


def export_addresses(m, ranges, others):
    """Use the observed in-memory export tables, not a potentially newer DLL on disk."""
    r = sorted(ranges)
    starts = [x[0] for x in r]
    def read(va, n):
        out = bytearray()
        while n:
            i = bisect_right(starts, va)-1
            if i < 0 or not r[i][0] <= va < r[i][1]:
                raise ValueError("memory not in dump")
            a,b,p = r[i]
            take = min(n,b-va)
            out.extend(m[p+va-a:p+va-a+take])
            va += take
            n -= take
        return out
    result = set()
    complete = 0
    for a,b in others:
        def field(rva, n):
            require(0 <= rva and rva+n <= b-a, "export read outside module")
            return read(a+rva,n)
        try:
            dos = field(0,64)
            require(dos[:2] == b"MZ", "missing DOS header")
            lf, = struct.unpack_from("<I",dos,60)
            nt = field(lf, 24)
            require(nt[:4] == b"PE\0\0", "missing PE header")
            opt = field(lf+24,struct.unpack_from("<H",nt,20)[0])
            magic = struct.unpack_from("<H",opt)[0]
            require(magic in (0x20b,0x10b), "unknown optional header")
            dd = 112 if magic == 0x20b else 96
            n_dirs, = struct.unpack_from("<I",opt,dd-4)
            erva,esize = struct.unpack_from("<II",opt,dd) if n_dirs else (0,0)
            if erva and esize:
                require(esize >= 40 and erva+esize <= b-a, "invalid export directory")
                tab = field(erva,40)
                nf, = struct.unpack_from("<I",tab,20)
                ft, = struct.unpack_from("<I",tab,28)
                require(nf <= 1000000, "implausible export count")
                blob = field(ft,nf*4)
                # Entries within the export directory are forwarder strings, not targets.
                result.update(a+x for (x,) in struct.iter_unpack("<I",blob)
                              if 0 < x < b-a and not erva <= x < erva+esize)
            complete += 1
        except (ValueError,struct.error):
            continue
    return result, complete


def compare(dump, exe, receipt, baseline):
    expected = json.loads(receipt.read_text(encoding="utf8"))
    old = json.loads(baseline.read_text(encoding="utf8"))
    hashes = dict(dump_sha256=sha(dump), disk_sha256=sha(exe))
    require(expected["sha256"] == hashes["dump_sha256"] and old["source_sha256"] == hashes["disk_sha256"],
            "input identity differs from capture or static-image receipt")
    pe = pefile.PE(str(exe), fast_load=True)
    h = pe.OPTIONAL_HEADER
    base0, size = h.ImageBase, h.SizeOfImage
    require(pe.FILE_HEADER.Machine == 0x8664 and h.Magic == 0x20b, "expected AMD64 PE32+")
    disk = np.zeros(size, dtype=np.uint8)
    live = np.empty_like(disk)
    header = h.SizeOfHeaders
    require(0 < header <= size and size % 4096 == 0, "unexpected PE layout")
    parts = [("PE headers", 0, header, header, header)]
    by_rva = sorted(pe.sections, key=lambda x: x.VirtualAddress)
    src = np.memmap(exe, mode="r", dtype="u1")
    disk[:header] = src[:header]
    for i, s in enumerate(by_rva):
        start, off, n = s.VirtualAddress, s.PointerToRawData, s.SizeOfRawData
        end = by_rva[i+1].VirtualAddress if i+1 < len(by_rva) else size
        vs = s.Misc_VirtualSize
        require(header <= start < end <= size and start + max(vs,n) <= end and off+n <= len(src),
                "inconsistent section bounds")
        disk[start:start+n] = src[off:off+n]
        parts.append((s.Name.rstrip(b"\0").decode("ascii"), start, end, n, vs))
    if header < by_rva[0].VirtualAddress:
        parts.insert(1, ("header alignment", header, by_rva[0].VirtualAddress, 0, 0))
    hashes["reconstructed_static_image_sha256"] = hashlib.sha256(disk).hexdigest()
    require(hashes["reconstructed_static_image_sha256"] == old["dump_sha256"], "baseline mapping mismatch")

    with dump.open("rb") as f, mmap.mmap(f.fileno(), 0, access=mmap.ACCESS_READ) as m:
        def u(fmt, pos):
            return struct.unpack_from("<" + fmt, m, pos)
        sig, _, count, directory, _, _, flags = u("4sIIIIIQ", 0)
        require(sig == b"MDMP" and flags & 2 and count < 4096, "not a full minidump")
        streams = {}
        for i in range(count):
            kind, length, off = u("III", directory + 12*i)
            require(off+length <= len(m), "stream outside dump")
            streams[kind] = off, length
        at, length = streams[4]
        num, = u("I", at)
        require(4+108*num <= length, "invalid module list")
        modules, selected = [], []
        for i in range(num):
            base, sz, check, stamp, ns = u("QIIII", at+4+108*i)
            ln, = u("I", ns)
            require(ln % 2 == 0 and ns+4+ln <= len(m), "invalid module name")
            name = Path(m[ns+4:ns+4+ln].decode("utf-16-le"))
            modules.append((base, base+sz))
            if name == exe:
                selected.append((base, sz, check, stamp))
        require(len(selected) == 1, "cannot uniquely identify main image by full path")
        base, sz, check, stamp = selected[0]
        require((sz,check,stamp) == (size,h.CheckSum,pe.FILE_HEADER.TimeDateStamp),
                "module identity fields differ; cannot assume same build")
        at, length = streams[9]
        nr, pos = u("QQ", at)
        require(16+16*nr <= length, "invalid Memory64List")
        pieces, all_ranges = [], []
        for i in range(nr):
            va, n = u("QQ", at+16+16*i)
            require(pos+n <= len(m), "truncated process memory")
            if n:
                all_ranges.append((va,va+n,pos))
            a, b = max(base,va), min(base+sz,va+n)
            if a < b:
                pieces.append((a-base,b-base,pos+(a-va)))
            pos += n
        cursor = 0
        for a,b,pos in sorted(pieces):
            require(a == cursor, "main image has a gap/overlap; refusing to count absent pages as zero")
            live[a:b] = np.frombuffer(m, dtype=np.uint8, count=b-a, offset=pos)
            cursor = b
        require(cursor == size, "main image is incomplete")
        at, length = streams[16]
        hs, es, nr = u("IIQ", at)
        require(es >= 48 and hs+es*nr <= length, "invalid MemoryInfoList")
        protection = Counter()
        for i in range(nr):
            va, alloc, _, _, n, state, prot, typ = u("QQIIQIII", at+hs+es*i)
            a, b = max(base,va), min(base+size,va+n)
            if a < b:
                require(alloc == base and state == 0x1000 and typ == 0x1000000,
                        "section not reported as committed MEM_IMAGE")
                protection[hex(prot)] += b-a
        require(sum(protection.values()) == size, "MemoryInfo coverage mismatch")
        other_modules = [(a,b) for a,b in modules if a != base]
        exports, scanned = export_addresses(m, all_ranges, other_modules)
    diff = disk != live
    countnz = lambda arr: int(np.count_nonzero(arr))
    rows = []
    pointer_summary = {}
    for name, a, b, raw, vs in parts:
        require(a % 4096 == b % 4096 == 0, "page accounting needs aligned region bounds")
        changed = countnz(diff[a:b])
        to_zero = countnz(diff[a:b] & (live[a:b] == 0))
        from_zero = countnz(diff[a:b] & (disk[a:b] == 0))
        initialized = min(raw, vs)
        init_changes = countnz(diff[a:a+initialized])
        zero_tail_changes = countnz(diff[a+initialized:a+vs])
        rows.append(dict(region=name, mapped_bytes=b-a, pages=(b-a)//4096,
                         changed_pages=countnz(diff[a:b].reshape(-1,4096).any(axis=1)),
                         changed_bytes=changed, file_initialized_diff=init_changes,
                         virtual_zero_tail_bytes=vs-initialized, virtual_zero_tail_diff=zero_tail_changes,
                         padding_diff=changed-init_changes-zero_tail_changes,
                         changed_to_zero=to_zero, changed_from_zero=from_zero,
                         changed_nonzero_to_nonzero=changed-from_zero-to_zero))
        if name in (".rdata",".idata"):
            # Check disjoint, naturally aligned pointer slots; count only bytes that differ.
            touched = np.flatnonzero(diff[a:b].reshape(-1,8).any(axis=1))
            aligned = sum_bytes = 0
            for idx in touched:
                r = a+8*int(idx)
                if struct.unpack_from("<Q",live,r)[0] in exports:
                    aligned += 1
                    sum_bytes += countnz(diff[r:r+8])
            pointer_summary[name] = dict(changed_aligned_words=len(touched),
                                         changed_words_with_external_export_value=aligned,
                                         diff_bytes_in_these_words=sum_bytes)
    # Count only IAT slots discoverable through declared descriptors. Do not infer
    # hidden imports, hooks, or the provenance of pointers from a single snapshot.
    pe.parse_data_directories(directories=[1, 9])
    imports = getattr(pe, "DIRECTORY_ENTRY_IMPORT", [])
    slots = {i.address-base0 for desc in imports for i in desc.imports}
    slots_changed = slots_into_module = slot_bytes = 0
    for r in slots:
        require(0 <= r <= size-8, "IAT slot outside image")
        n = countnz(diff[r:r+8])
        slots_changed += bool(n)
        slot_bytes += n
        ptr = struct.unpack_from("<Q", live, r)[0]
        slots_into_module += bool(n and any(start <= ptr < end for start,end in modules))
    tls = getattr(pe,"DIRECTORY_ENTRY_TLS",None)
    tls_index = None
    if tls:
        r = tls.struct.AddressOfIndex-base0
        if 0 <= r <= size-4:
            tls_index = dict(disk=struct.unpack_from("<I",disk,r)[0],
                             runtime=struct.unpack_from("<I",live,r)[0],
                             changed_bytes=countnz(diff[r:r+4]))
    changed = countnz(diff)
    require(sum(r["mapped_bytes"] for r in rows) == size and sum(r["changed_bytes"] for r in rows)==changed,
            "section totals disagree")
    sec = h.DATA_DIRECTORY[4]
    result = dict(**hashes, dump_name=dump.name, disk_file=str(exe), pid=expected["pid"],
                  capture_time=expected["time"], preferred_base=hex(base0), runtime_base=hex(base),
                  base_delta=base-base0, pe_timestamp=hex(stamp), pe_checksum=hex(check),
                  disk_file_bytes=len(src), size_of_image=size, captured_ranges=len(pieces),
                  committed_image_protection_bytes=dict(protection), certificate_table_file_bytes=sec.Size,
                  changed_bytes=changed, identical_bytes=size-changed, changed_pages=sum(r["changed_pages"] for r in rows),
                  pages=size//4096, regions=rows, disk_import_descriptors=len(imports),
                  disk_import_slots=len(slots), changed_import_slots=slots_changed,
                  changed_slots_point_into_listed_modules=slots_into_module, changed_import_slot_bytes=slot_bytes,
                  other_modules=len(other_modules), other_export_tables_checked_including_empty=scanned,
                  pointer_evidence=pointer_summary,
                  tls_index=tls_index, disk_base_relocation_directory_bytes=h.DATA_DIRECTORY[5].Size)
    pe.close()
    return result


if __name__ == "__main__":
    p = argparse.ArgumentParser(description=__doc__)
    for name in ("dump","exe","capture_receipt","static_receipt","output"):
        p.add_argument(name, type=Path)
    a = p.parse_args()
    report = compare(a.dump, a.exe.resolve(strict=True), a.capture_receipt, a.static_receipt)
    with a.output.open("x", encoding="utf8") as f:
        json.dump(report, f, indent=2, ensure_ascii=False)
        f.write("\n")
