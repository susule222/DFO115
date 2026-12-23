"""Independent check of recovered descriptor bytes (optional Google protobuf runtime)."""
import json
from pathlib import Path
from google.protobuf import descriptor_pb2, descriptor_pool

root = Path(__file__).resolve().parents[1] / 'evidence'
report = json.loads((root / 'schemas.json').read_text(encoding='utf-8'))
files = {}
for row in report['descriptors']:
    data = (root / row['raw']).read_bytes()
    descriptor = descriptor_pb2.FileDescriptorProto.FromString(data)
    assert (descriptor.name, descriptor.package) == (row['name'], row['package'])
    assert descriptor.SerializeToString(deterministic=True) == data, descriptor.name
    files[descriptor.name] = descriptor

pool = descriptor_pool.DescriptorPool()
built = set()

def add(name):
    if name in built:
        return
    descriptor = files[name]
    for dep in descriptor.dependency:
        add(dep)
    assert pool.Add(descriptor).name == name
    built.add(name)
    print(f'OK parse, deterministic round-trip and descriptor pool: {name}')

for name in files:
    add(name)
relay = pool.FindMessageTypeByName('DNFPB.relay.RELAY.REQ')
assert relay.fields_by_number[4].name == 'data'
assert relay.fields_by_number[4].type == descriptor_pb2.FieldDescriptorProto.TYPE_BYTES
print('OK RELAY.REQ field 4 is opaque bytes; no game payload interpretation')
