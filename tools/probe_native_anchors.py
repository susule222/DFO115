"""Bounded DFO x64 static anchor probe. No client execution or network I/O."""
import argparse
import bisect
import hashlib
import json
import mmap
from pathlib import Path
import re
import struct

import pefile

TOKENS = re.compile(r'(?:^|[^a-z0-9])(?:'
                    r'CHECK_CONNECTION|CONNECTING_GATE|CHANNEL_LIST|CHANNEL_INFO|SELECT_CHANNEL|'
                    r'CONFIG_CHANNEL_SELECT_SERVER(?:_FIRST)?|'
                    r'CHARAC_LIST|CHARACTER_LIST|SELECT_CHARAC|CREATE_CHARAC|ENTER_TOWN|START_GAME|'
                    r'GAME_LOGIN|CHANNEL_LOGIN|PACKET_HEADER|NOTI_CHANNEL|CHECK_CLIENT_VERSION'
                    r')(?:[^a-z0-9]|$)', re.I)
WIDE = re.compile(rb'(?:[\x20-\x7e]\x00){8,240}')
ASCII = re.compile(rb'[\x20-\x7e]{8,240}')
RIP = re.compile(rb'[\x40-\x4f]?[\x8b\x8d][\x05\x0d\x15\x1d\x25\x2d\x35\x3d]....', re.S)
IAT_BRANCH = re.compile(rb'\xff[\x15\x25]....', re.S)


def analyze(path):
    pe = pefile.PE(str(path), fast_load=True)
    pe.parse_data_directories(directories=[3])
    starts = sorted((x.struct.BeginAddress,x.struct.EndAddress)
                    for x in getattr(pe,'DIRECTORY_ENTRY_EXCEPTION',[]))
    begins = [i[0] for i in starts]
    regions = {x.Name.rstrip(b'\0'):x for x in pe.sections}
    pe.parse_data_directories(directories=[1,13])
    imports = {}
    socket_iat = {}
    image_base = pe.OPTIONAL_HEADER.ImageBase
    for kind in ('DIRECTORY_ENTRY_IMPORT','DIRECTORY_ENTRY_DELAY_IMPORT'):
        for entry in getattr(pe,kind,[]):
            name=entry.dll.decode('ascii','replace')
            if name.casefold() in ('ws2_32.dll','wininet.dll','winhttp.dll'):
                imports[name]=[i.name.decode('ascii','replace') if i.name else f'ordinal:{i.ordinal}'
                               for i in entry.imports]
                if name.casefold() == 'ws2_32.dll':
                    socket_iat.update({i.address-image_base:i.name.decode('ascii','replace')
                                      for i in entry.imports if i.name in (b'connect',b'WSAConnect')})
    socket_calls = []
    rdata = regions[b'.rdata']
    code = regions[b'.text']
    with path.open('rb') as f, mmap.mmap(f.fileno(),0,access=mmap.ACCESS_READ) as image:
        identity = hashlib.sha256(image).hexdigest()
        data_offset = rdata.PointerToRawData
        data_end=data_offset+rdata.SizeOfRawData
        anchors={}
        for expr, enc in ((WIDE,'utf-16le'),(ASCII,'ascii')):
            for hit in expr.finditer(image,data_offset,data_end):
                label = hit.group().decode(enc)
                if TOKENS.search(label):
                    rva = rdata.VirtualAddress + hit.start() - data_offset
                    anchors[rva]={'text':label,'encoding':enc,'file_offset':hit.start(),'rva':rva,'references':[]}
        for hit in RIP.finditer(image,code.PointerToRawData,code.PointerToRawData+code.SizeOfRawData):
            next_rva=code.VirtualAddress+hit.end()-code.PointerToRawData
            disp,=struct.unpack_from('<i',image,hit.end()-4)
            if next_rva + disp not in anchors:
                continue
            at = next_rva - (hit.end()-hit.start())
            i=bisect.bisect_right(begins,at)-1
            bounds=starts[i] if i>=0 and at < starts[i][1] else None
            event={'instruction_file_offset':hit.start(),'instruction_rva':at,'unwind_function_rva':bounds}
            anchors[next_rva+disp]['references'].append(event)
        for hit in IAT_BRANCH.finditer(image,code.PointerToRawData,code.PointerToRawData+code.SizeOfRawData):
            next_rva=code.VirtualAddress+hit.end()-code.PointerToRawData
            disp,=struct.unpack_from('<i',image,hit.end()-4)
            name=socket_iat.get(next_rva+disp)
            if name is None:
                continue
            at=next_rva-6
            i=bisect.bisect_right(begins,at)-1
            fn=starts[i] if i>=0 and at<starts[i][1] else None
            socket_calls.append({'procedure_import':name,'instruction_rva':at,
                'instruction_file_offset':hit.start(),'unwind_function_rva':fn,
                'kind':'call' if image[hit.start()+1]==0x15 else 'jump'})
    pe.close()
    return {'client':str(path),'sha256':identity,'confidence':'static references only; not wire identifiers',
            'module_image_base':image_base,'network_imports':imports,'socket_connect_static_refs':socket_calls,
            'anchors':list(sorted(anchors.values(), key=lambda i:i['rva']))}


def main():
    p=argparse.ArgumentParser(description=__doc__)
    p.add_argument('exe',type=Path)
    p.add_argument('output',type=Path)
    a=p.parse_args()
    result=analyze(a.exe)
    a.output.write_text(json.dumps(result,indent=2)+'\n',encoding='utf-8')
    for item in result['anchors']:
        if not item['references']:
            continue
        print(hex(item['rva']), item['text'], [hex(r['instruction_rva']) for r in item['references']])


if __name__ == '__main__':
    main()
