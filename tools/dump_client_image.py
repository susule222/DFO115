"""Build an offline, RVA-indexed DFO.exe image; never load or run the client."""
import argparse
import hashlib
import json
from pathlib import Path
from tempfile import TemporaryDirectory

import pefile
from inspect_client import disk_files, scan_manifest


def digest(path):
    with path.open("rb") as f:
        return hashlib.file_digest(f, "sha256").hexdigest()


def chunks(f, n):
    while n:
        data = f.read(min(1 << 20, n))
        if not data:
            raise EOFError("short read")
        n -= len(data)
        yield data


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("client", type=Path)
    parser.add_argument("output_dir", type=Path)
    args = parser.parse_args()
    root = args.client.resolve(strict=True)
    source = root / "DFO.exe"
    out = args.output_dir.resolve()
    if not root.is_dir() or out.is_relative_to(root):
        parser.error("expected an expanded client directory; output must be outside it")
    out.mkdir(parents=True, exist_ok=True)
    target = out / "DFO.static-image.dump"
    sidecar = target.with_suffix(".json")
    if target.exists() or sidecar.exists():
        parser.error("output exists; select a new output directory")

    disk = disk_files(root)
    manifest = scan_manifest(root / "package.lst")
    source_hash = digest(source)
    size = source.stat().st_size
    with pefile.PE(str(source), fast_load=True) as pe:
        oh = pe.OPTIONAL_HEADER
        image_size, headers = oh.SizeOfImage, oh.SizeOfHeaders
        if oh.Magic != 0x20B or pe.FILE_HEADER.Machine != 0x8664:
            raise ValueError("expected AMD64 PE32+")
        if not 0 < headers <= min(size, image_size) or image_size > 1 << 30:
            raise ValueError("unexpected image bounds")
        sections = [
            dict(name=s.Name.rstrip(b"\0").decode("ascii"), rva=s.VirtualAddress,
                 virtual_size=s.Misc_VirtualSize, raw_offset=s.PointerToRawData,
                 raw_size=s.SizeOfRawData, characteristics=hex(s.Characteristics))
            for s in sorted(pe.sections, key=lambda s: s.VirtualAddress)
        ]
        report = dict(kind="offline-pe-image", source=str(source), source_bytes=size,
                      source_sha256=source_hash, machine="AMD64", image_base=hex(oh.ImageBase),
                      entry_rva=hex(oh.AddressOfEntryPoint), image_bytes=image_size,
                      header_bytes=headers, sections=sections)
    prev = headers
    for s in sections:
        end = s["rva"] + max(s["raw_size"], s["virtual_size"])
        if prev > s["rva"] or end > image_size or s["raw_offset"] + s["raw_size"] > size:
            raise ValueError(f"overlapping or out-of-range section: {s['name']}")
        prev = end
    spans = [(0, 0, headers, report, "header_sha256")]
    spans += [(s["raw_offset"], s["rva"], s["raw_size"], s, "raw_sha256") for s in sections]

    with TemporaryDirectory(dir=out) as work:
        image = Path(work) / target.name
        with source.open("rb") as src, image.open("xb") as dst:
            dst.truncate(image_size)
            for off, rva, n, _, _ in spans:
                src.seek(off)
                dst.seek(rva)
                for data in chunks(src, n):
                    dst.write(data)

        # Read the finished file sequentially, checking every byte, including gaps.
        with source.open("rb") as src, image.open("rb") as dst:
            for off, rva, n, record, field in spans:
                if any(buf.count(0) != len(buf) for buf in chunks(dst, rva - dst.tell())):
                    raise ValueError("nonzero gap")
                src.seek(off)
                h = hashlib.sha256()
                for buf in chunks(src, n):
                    if dst.read(len(buf)) != buf:
                        raise ValueError(f"mismatch in span at RVA {rva:#x}")
                    h.update(buf)
                record[field] = h.hexdigest()
            if any(buf.count(0) != len(buf) for buf in chunks(dst, image_size - dst.tell())):
                raise ValueError("nonzero tail")
            if dst.read(1):
                raise ValueError("unexpected bytes after image")
        if digest(source) != source_hash:
            raise ValueError("source changed during capture")
        listed = manifest.get("dfo.exe")
        report.update(
            dump=target.name, dump_sha256=digest(image), verification="passed",
            mapped_file_bytes=sum(span[2] for span in spans),
            zero_fill_bytes=image_size - sum(span[2] for span in spans),
            directory_files=len(disk), directory_bytes=sum(item[2] for item in disk.values()),
            manifest_entries=len(manifest), manifest_dfo_sha256=listed["sha256"] if listed else None,
            manifest_dfo_matches=bool(listed and listed["sha256"] == source_hash and listed["bytes"] == size),
            layout="dump offset = RVA; preferred VA = image_base + RVA",
            scope="File headers and section raw bytes at their RVAs, other bytes zero. No overlay, loader fixups, unpacking, heap, registers or threads. Not a Windows minidump.")
        temp_report = Path(work) / sidecar.name
        temp_report.write_text(json.dumps(report, indent=2, ensure_ascii=False) + "\n", encoding="utf-8")
        image.rename(target)
        temp_report.rename(sidecar)
    print(f"{target}\n{report['dump_sha256']}  {image_size} bytes; {len(sections)} sections verified")


if __name__ == "__main__":
    main()
