#!/usr/bin/env python3
# The game's own protobuf message formats, written out as .proto text.
#   python3 tools/extract_protos.py <your libscorpio-neon.so> [out folder, default "proto"]
# libscorpio carries the serialized FileDescriptorProto of every .proto it was built from (LandData.proto,
# WholeLandTokenData.proto, AuthData.proto, ...): this finds each one, parses it and prints it as .proto text.
# The built-in server's replies (src/server/town.c) follow these formats. Needs: pip install protobuf.
# The output comes from the user's own copy of the game: keep it on your PC, do not put it in the project.
import re
from google.protobuf import descriptor_pb2
import sys
P = sys.argv[1] if len(sys.argv) > 1 else "lib/libscorpio-neon.so"
blob=open(P,'rb').read()
OUT = sys.argv[2] if len(sys.argv) > 2 else "proto"
import os
os.makedirs(OUT, exist_ok=True)

def varint(b, i):
    r=0; s=0
    while True:
        if i>=len(b): raise ValueError
        c=b[i]; i+=1; r|=(c&0x7f)<<s; s+=7
        if not c&0x80: return r,i
        if s>63: raise ValueError

def walk(b, i):
    start=i
    while i < len(b):
        try:
            tag,j=varint(b,i)
        except ValueError: break
        fn=tag>>3; wt=tag&7
        if fn<1 or fn>12: break
        if wt==0:
            try: _,j=varint(b,j)
            except ValueError: break
        elif wt==2:
            try: n,j=varint(b,j)
            except ValueError: break
            if j+n>len(b): break
            j+=n
        else: break
        i=j
    return i

found={}
for m in re.finditer(rb'\x0a([\x05-\x40])([A-Za-z0-9_/]+\.proto)', blob):
    n=m.group(1)[0]; name=m.group(2)
    if len(name)!=n: continue
    s=m.start(); e=walk(blob,s)
    try:
        fd=descriptor_pb2.FileDescriptorProto(); fd.ParseFromString(blob[s:e])
    except Exception as ex:
        continue
    if not fd.message_type and not fd.enum_type: continue
    key=fd.name
    if key in found and len(found[key][1])>=e-s: continue
    found[key]=(s, blob[s:e], fd)

def field_type(f):
    T=descriptor_pb2.FieldDescriptorProto
    names={T.TYPE_DOUBLE:'double',T.TYPE_FLOAT:'float',T.TYPE_INT64:'int64',T.TYPE_UINT64:'uint64',T.TYPE_INT32:'int32',
           T.TYPE_FIXED64:'fixed64',T.TYPE_FIXED32:'fixed32',T.TYPE_BOOL:'bool',T.TYPE_STRING:'string',T.TYPE_BYTES:'bytes',
           T.TYPE_UINT32:'uint32',T.TYPE_SFIXED32:'sfixed32',T.TYPE_SFIXED64:'sfixed64',T.TYPE_SINT32:'sint32',T.TYPE_SINT64:'sint64'}
    if f.type in (T.TYPE_MESSAGE,T.TYPE_ENUM,T.TYPE_GROUP): return f.type_name
    return names[f.type]

def emit_msg(m, ind, out):
    out.append(ind+'message %s {'%m.name)
    for e in m.enum_type: emit_enum(e, ind+'  ', out)
    for nm in m.nested_type: emit_msg(nm, ind+'  ', out)
    L={1:'optional',2:'required',3:'repeated'}
    for f in m.field:
        d=' [default = %s]'%f.default_value if f.HasField('default_value') else ''
        out.append(ind+'  %s %s %s = %d%s;'%(L[f.label], field_type(f), f.name, f.number, d))
    out.append(ind+'}')

def emit_enum(e, ind, out):
    out.append(ind+'enum %s {'%e.name)
    for v in e.value: out.append(ind+'  %s = %d;'%(v.name, v.number))
    out.append(ind+'}')

for key,(s,b,fd) in sorted(found.items()):
    out=['// %s (%d bytes at %#x in libscorpio)'%(fd.name,len(b),s), 'package %s;'%fd.package]
    for d in fd.dependency: out.append('import "%s";'%d)
    for e in fd.enum_type: emit_enum(e,'',out)
    for m in fd.message_type: emit_msg(m,'',out)
    open(OUT+'/'+fd.name.replace('/','_'),'w').write('\n'.join(out)+'\n')
    print(fd.name, len(fd.message_type), 'messages')
