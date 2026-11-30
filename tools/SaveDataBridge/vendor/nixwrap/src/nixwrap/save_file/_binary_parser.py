"""UE3 binary property-stream parser.

Reads Rocket League's tagged-property binary format into Python dicts.

Ported from RLSaveViewer main.py parse_property_stream / _parse_* routines.
"""

from __future__ import annotations

import struct

from nixwrap.save_file._crypto import TYPE_TAGS, SPECIAL_STRUCTS, OBJHEADER
from nixwrap.save_file._validation import bounded,span,invalid,MAX_STRING_BYTES,object_limit,SaveProblem


# String I/O

@bounded
def read_ue3(data: bytes, offset: int) -> tuple[str, int]:
    """Read a UE3-style length-prefixed string.

    Positive length = engine 8-bit characters, widened byte-for-byte.
    Negative length = UTF-16-LE/UCS-2 code units. Both include the terminator.
    """
    span(data,offset,4,'string_length')
    length = struct.unpack_from('<i', data, offset)[0]
    offset += 4
    if length == 0:
        return "", offset
    if length < 0:
        byte_count = (-length) * 2
        if byte_count>MAX_STRING_BYTES:invalid('string_length','String resource limit exceeded',declared=byte_count)
        span(data,offset,byte_count,'string_span')
        raw = data[offset:offset + byte_count]
        if raw[-2:]!=b'\x00\x00':invalid('string_terminator','Missing UTF-16 terminator')
        raw = raw[:-2]
        # UE also stores UCS-2 code units: retain an isolated surrogate exactly
        # rather than rejecting a valid archive or substituting another name.
        return raw.decode('utf-16-le',errors='surrogatepass'), offset + byte_count
    if length > 0:
        if length>MAX_STRING_BYTES:invalid('string_length','String resource limit exceeded',declared=length)
        span(data,offset,length,'string_span')
        if data[offset+length-1]!=0:invalid('string_terminator','Missing string terminator')
        # FString's positive length is not a UTF-8 marker. In particular e9 in
        # an accented player/preset name is one character, not a broken sequence.
        s = data[offset:offset + length - 1].decode('latin-1')
        return s, offset + length
    return "", offset


# Property stream

@bounded
def parse_property_stream(data: bytes, offset: int) -> tuple[dict, int]:
    """Read tagged props until the None sentinel.

    Handles fixed-size arrays via a vidx (value index) mechanism:
    when the same prop name appears multiple times they get collected
    into a list keyed by vidx.
    """
    props: dict = {}
    fixed: dict[str, dict[int, object]] = {}

    while True:
        name, offset = read_ue3(data, offset)
        if name == "None":
            break

        tag_offset = offset
        tag, offset = read_ue3(data, offset)

        if tag not in TYPE_TAGS:
            # no type tag so recurse: either a value-type struct or class-in-array
            offset = tag_offset
            inner, offset = parse_property_stream(data, offset)
            inner["__type"] = name
            val = inner
            vidx = 0
        else:
            span(data,offset,8,'property_tag')
            vlen = struct.unpack_from('<i', data, offset)[0]; offset += 4
            vidx = struct.unpack_from('<i', data, offset)[0]; offset += 4
            if vlen<0 or vidx<0 or vidx>65535:invalid('property_tag','Invalid property length or fixed-array index',length=vlen,index=vidx)
            val, offset = _parse_value(data, offset, tag, vlen)

        if vidx != 0:
            fixed.setdefault(name, {})[vidx] = val
        elif name in props or name in fixed:
            fixed.setdefault(name, {})[vidx] = val
        else:
            props[name] = val

    for name, idxmap in fixed.items():
        if name in props:
            idxmap[0] = props.pop(name)
        props[name] = [idxmap[i] for i in sorted(idxmap)]

    return props, offset


# Value parsers

@bounded
def _parse_value(data: bytes, offset: int, tag: str,
                 vlen: int = 0) -> tuple[object, int]:
    """Dispatch on UE3 type tag."""
    if vlen<0:invalid('property_length','Negative property length',length=vlen)
    size={'BoolProperty':1,'IntProperty':4,'QWordProperty':8,'FloatProperty':4,'ObjectProperty':4}.get(tag)
    if size is not None:span(data,offset,size,'scalar_span')
    if size is not None and tag!='BoolProperty' and vlen!=size:
        invalid('scalar_length','Scalar length differs from its type',declared=vlen,expected=size)
    if vlen and tag not in ('StructProperty','ByteProperty','BoolProperty'):span(data,offset,vlen,'property_span')
    if tag == "BoolProperty":
        return bool(data[offset]), offset + 1
    elif tag == "IntProperty":
        return struct.unpack_from('<i', data, offset)[0], offset + 4
    elif tag == "QWordProperty":
        return struct.unpack_from('<Q', data, offset)[0], offset + 8
    elif tag == "FloatProperty":
        return round(struct.unpack_from('<f', data, offset)[0], 6), offset + 4
    elif tag in ("StrProperty", "NameProperty"):
        return read_ue3(data, offset)
    elif tag == "ByteProperty":
        tn, offset = read_ue3(data, offset)
        if tn == "None":
            span(data,offset,1,'byte_span')
            return data[offset], offset + 1
        val, offset = read_ue3(data, offset)
        return val, offset
    elif tag == "ObjectProperty":
        reference=struct.unpack_from('<i', data, offset)[0]
        limit=object_limit.get()
        if limit is not None and not -1<=reference<limit:invalid('object_reference','Object reference is outside the table',reference=reference,count=limit)
        return reference, offset + 4
    elif tag == "StructProperty":
        return _parse_struct(data, offset)
    elif tag == "ArrayProperty":
        return _parse_array(data, offset, vlen)
    raise ValueError(f"Unknown tag {tag!r} at offset {offset}")


@bounded
def _parse_struct(data: bytes, offset: int) -> tuple[dict | str, int]:
    """Parse a StructProperty body."""
    tn, offset = read_ue3(data, offset)

    # ISpecialSerialized: fixed binary layout
    if tn == "Vector":
        span(data,offset,12,'vector_span')
        x, y, z = struct.unpack_from('<fff', data, offset)
        return {"x": round(x, 6), "y": round(y, 6), "z": round(z, 6)}, offset + 12
    if tn == "Rotator":
        span(data,offset,12,'rotator_span')
        p, y, r = struct.unpack_from('<fff', data, offset)
        return {"pitch": round(p, 6), "yaw": round(y, 6), "roll": round(r, 6)}, offset + 12
    if tn == "Guid":
        span(data,offset,16,'guid_span')
        a, b, c, d = struct.unpack_from('<IIII', data, offset)
        return f"{a:08X}-{b:08X}-{c:08X}-{d:08X}", offset + 16

    # Class in an array: TypeName + 0xFFFFFFFF marker + property stream
    span(data,offset,4,'struct_span')
    marker = struct.unpack_from('<I', data, offset)[0]
    if marker == OBJHEADER:
        props, offset = parse_property_stream(data, offset + 4)
        props["__type"] = tn
        return props, offset

    # Value-type struct: property stream follows immediately after type name
    props, offset = parse_property_stream(data, offset)
    props["__type"] = tn
    return props, offset


@bounded
def _parse_array(data: bytes, offset: int, vlen: int) -> tuple[list, int]:
    """Parse an ArrayProperty body."""
    if vlen<4:invalid('array_length','Array body is shorter than its count',length=vlen)
    span(data,offset,vlen,'array_span');end=offset+vlen
    count = struct.unpack_from('<i', data, offset)[0]
    offset += 4
    if count<0 or count>2000000 or count>vlen-4:invalid('array_count','Impossible array count',count=count,available=vlen-4)
    if count == 0:
        if offset!=end:invalid('array_length','Empty array has trailing data')
        return [], offset

    # Heuristic: uniform arrays have a known per-element size
    payload = vlen - 4
    elem_hint = payload // count if payload > 0 and payload%count==0 else 0
    elems: list = []

    if elem_hint == 4:          # int32 array
        for _ in range(count):
            elems.append(struct.unpack_from('<i', data, offset)[0])
            offset += 4
        return elems, offset
    if elem_hint == 1:          # bool array
        for _ in range(count):
            elems.append(data[offset])
            offset += 1
        return elems, offset
    if elem_hint == 8:          # uint64 array
        for _ in range(count):
            elems.append(struct.unpack_from('<Q', data, offset)[0])
            offset += 8
        return elems, offset

    # Fallback: sniff each element
    data=data[:end]
    for _ in range(count):
        before=offset
        elem, offset = _parse_array_elem(data, offset)
        if offset<=before or offset>end:invalid('array_element','Array element did not stay inside its body')
        elems.append(elem)
    if offset!=end:invalid('array_length','Array elements did not consume the declared body',used=offset,expected=end)
    return elems, offset


@bounded
def _parse_array_elem(data: bytes, offset: int) -> tuple[object, int]:
    """Sniff the type of a single array element (no type tags in arrays)."""
    try:
        s, after1 = read_ue3(data, offset)
    except (UnicodeDecodeError, struct.error):
        span(data,offset,4,'array_scalar')
        return struct.unpack_from('<i', data, offset)[0], offset + 4

    if s == "None":
        return {}, after1

    if not s:
        return s, after1

    # The final element of a string array has no following token to sniff.
    # A complete string is already bounded; parsing the next element (if any)
    # still validates its own length and terminator.
    if after1 == len(data):
        return s, after1

    # Class element: TypeName + 0xFFFFFFFF + propstream
    if after1 + 4 <= len(data) and \
       struct.unpack_from('<I', data, after1)[0] == OBJHEADER:
        props, off = parse_property_stream(data, after1 + 4)
        props["__type"] = s
        return props, off

    # Sniff: is the next token a property name or a type tag?
    try:
        maybe_prop, after2 = read_ue3(data, after1)

        if maybe_prop == "StructProperty":
            content = after2 + 8
            if content + 4 <= len(data) and \
               struct.unpack_from('<I', data, content)[0] == OBJHEADER:
                content += 4
            props, off = parse_property_stream(data, content)
            props["__type"] = s
            return props, off

        if maybe_prop in TYPE_TAGS:
            props, off = parse_property_stream(data, offset)
            return props, off

        if after2 == len(data):
            return s, after1
        maybe_tag, _ = read_ue3(data, after2)
        if '.' in s and maybe_tag in TYPE_TAGS:
            props, off = parse_property_stream(data, after1)
            props["__type"] = s
            return props, off
    except SaveProblem:
        raise
    except (UnicodeError,ValueError,struct.error):
        pass

    return s, after1
