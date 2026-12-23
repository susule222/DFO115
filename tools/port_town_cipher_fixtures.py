from pathlib import Path
import hashlib,json
root=Path.cwd();source=Path(r'D:\DNF project\service\100服务端\100us\server-us100\internal\game\wire');base=Path('tests/rc6_selftest.cpp').read_text()
p=root/'third_party/dfo-town-ciphers';p.mkdir(exist_ok=True,parents=True)
for name,keysize,blocksize in [('multi2',40,8),('xor32',8,4)]:
 vec=source/f'testdata/native_{name}_vectors.json';vectors=json.loads(vec.read_text());original=source/f'{name}.go'
 (root/f'tests/fixtures/{name}_native_vectors.json').write_text(json.dumps(vectors,indent=2)+'\n')
 (p/f'{name}-PROVENANCE.json').write_text(json.dumps({'source':str(original),'source_sha256':hashlib.sha256(original.read_bytes()).hexdigest(),'retained_native_vector_source':str(vec),'retained_native_vector_sha256':hashlib.sha256(vec.read_bytes()).hexdigest(),'retained_native_vectors':len(vectors),'no_network_operations':True,'not_verified':'115US runtime compatibility'},indent=2)+'\n')
 s=base.replace('rc6.hpp',name+'.hpp').replace('dfo115::rc6','dfo115::'+name).replace('RC6',name)
 start=s.index('    {\n    const auto key=unhex(');end=s.index('    const auto option=')
 block=''
 for v in vectors:
  block+='    {\n'+f'    const auto key=unhex("{v["key"]}"), plain=unhex("{v["plain"]}"), expected=unhex("{v["cipher"]}");\n'
  block+=f'''    const dfo115::{name}::Cipher cipher(key); Bytes e(plain.size()), d(plain.size());
    for(std::size_t i=0;i<plain.size();i+={blocksize}){{
        cipher.encrypt(std::span<const byte>(plain).subspan(i,{blocksize}),std::span<byte>(e).subspan(i,{blocksize}));
        cipher.decrypt(std::span<const byte>(expected).subspan(i,{blocksize}),std::span<byte>(d).subspan(i,{blocksize}));
    }}
    require(e==expected,"native encryption mismatch");require(d==plain,"native decryption mismatch");
    for(std::size_t i=0;i<plain.size();i+={blocksize})cipher.encrypt(std::span<const byte>(d).subspan(i,{blocksize}),std::span<byte>(d).subspan(i,{blocksize}));
    require(d==expected,"in-place encrypt");
    for(std::size_t i=0;i<plain.size();i+={blocksize})cipher.decrypt(std::span<const byte>(d).subspan(i,{blocksize}),std::span<byte>(d).subspan(i,{blocksize}));
    require(d==plain,"in-place decrypt");
    }}
'''
 block+=f'''    Bytes key({keysize}),plain({blocksize}),out({blocksize});dfo115::{name}::Cipher c(key);
    rejects([&]{{dfo115::{name}::Cipher bad(Bytes({keysize-1}));}});
    rejects([&]{{dfo115::{name}::Cipher bad(Bytes({keysize+1}));}});
    rejects([&]{{c.encrypt(std::span<const byte>(plain).first({blocksize-1}),out);}});
    rejects([&]{{c.decrypt(plain,std::span<byte>(out).first({blocksize-1}));}});
    rejects([&]{{c.encrypt(Bytes({blocksize+1}),out);}});
    rejects([&]{{Bytes bad({blocksize+1});c.decrypt(plain,bad);}});
'''
 if name=='xor32':block+='''    auto altered=key;for(std::size_t i=0;i<4;++i)altered[i]=0xff;const dfo115::xor32::Cipher alteredCipher(altered);Bytes e1(4),e2(4);c.encrypt(plain,e1);alteredCipher.encrypt(plain,e2);require(e1==e2,"XOR32 first4 should be ignored");
'''
 s=s[:start]+block+s[end:]
 s=s.replace('std::array<byte,60> k{};std::array<byte,16> p{},e{},d{};',f'std::array<byte,{keysize}> k{{}};std::array<byte,{blocksize}> p{{}},e{{}},d{{}};')
 s=s.replace('for(unsigned i=0;i<60;++i)k[i]',f'for(unsigned i=0;i<{keysize};++i)k[i]').replace('for(unsigned i=0;i<16;++i)p[i]',f'for(unsigned i=0;i<{blocksize};++i)p[i]')
 s=s.replace(',\\"key_tail_ignored\\":true','').replace('\\"native_vectors\\":3',f'\\"native_vectors\\":{len(vectors)}')
 Path(f'tests/{name}_selftest.cpp').write_text(s)
