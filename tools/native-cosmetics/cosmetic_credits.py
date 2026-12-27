"""Static wallet display and local shop bundle ownership helper."""
import struct
from underglow_package import Script,bytes_code,ref,integer,native
def build_changes(p,amount,enabled=True):
    if type(amount) is not int or not 0<=amount<=2000000000:raise ValueError("Invalid cosmetic credit amount.")
    if not enabled:return {}
    symbols={p.resolve_object_path(i):i for i in range(1,len(p.exports)+1)}
    changes={}
    for callback in ("Init","Update"):
        index=symbols["GFxData_WalletCurrency_TA."+callback]
        raw=p.object_data(p.exports[index-1]);memory,size=struct.unpack_from("<II",raw,40);stock=raw[48:48+size]
        if not stock.endswith(b"\x04\x0b\x4c"):raise ValueError("Unsupported wallet display callback.")
        script=Script();script.unless(native(0x9a,ref(1,symbols["GFxData_WalletCurrency_TA.CurrencyID"]),integer(13)),"done")
        script.add(bytes_code(b"\x0f")+ref(1,symbols["GFxData_WalletCurrency_TA.Amount"])+integer(amount))
        script.mark("done");script.add(bytes_code(b"\x04\x0b\x4c"));extra=script.finish(memory-3)
        result=bytearray(raw[:48]+stock[:-3]+extra.data+raw[48+size:]);struct.pack_into("<II",result,40,memory-3+extra.memory,size-3+len(extra.data));changes[index]=bytes(result)
    return changes

def build_shop_ownership_changes(p,enabled=True):
    """Allow bundles with injected offline items to mark as owned when all online items are owned untradeable."""
    if not enabled:return {}
    symbols={p.resolve_object_path(i):i for i in range(1,len(p.exports)+1)}
    fn_path="GFxData_ShopCatalogue_TA.__GFxData_ShopCatalogue_TA__SetOwnedDeliverableProducts_0x2"
    index=symbols.get(fn_path)
    if index is None:return {}
    prop_untradeable=symbols.get("_ShopTypes_TA.ShopDeliverable.bOwnedUntradeable")
    prop_is_owned=symbols.get("_ShopTypes_TA.ShopDeliverable.IsOwned")
    struct_deliv=symbols.get("_ShopTypes_TA.ShopDeliverable")
    param_p=symbols.get(fn_path+".P")
    ret_val=symbols.get(fn_path+".ReturnValue")
    if None in (prop_untradeable,prop_is_owned,struct_deliv,param_p,ret_val):return {}
    raw=p.object_data(p.exports[index-1]);memory,size=struct.unpack_from("<II",raw,40);stock=raw[48:48+size]
    expected_prefix=b"\x04\x2d\x35"+struct.pack("<ii",prop_untradeable,struct_deliv)+b"\x00\x00\x2b"+struct.pack("<i",param_p)
    expected_suffix=b"\x04\x3a"+struct.pack("<i",ret_val)+b"\x4c"
    if stock!=expected_prefix+expected_suffix:return {}
    lhs=b"\x2d\x35"+struct.pack("<ii",prop_untradeable,struct_deliv)+b"\x00\x00\x2b"+struct.pack("<i",param_p)
    rhs=b"\x2d\x35"+struct.pack("<ii",prop_is_owned,struct_deliv)+b"\x00\x00\x2b"+struct.pack("<i",param_p)
    # In 64-bit UE3 bytecode, each 4-byte object reference expands to 8 bytes in memory (+4 each, 3 refs -> +12).
    # JumpIfNot (0x07 + u16 target = 3 bytes) + lhs (17 + 12 = 29 mem) + return true (0x04 0x27 = 2 bytes) = 34 mem.
    rhs_target=3+(len(lhs)+12)+2
    # if (P.bOwnedUntradeable) return true; return P.IsOwned;
    new_code=b"\x07"+struct.pack("<H",rhs_target)+lhs+b"\x04\x27\x04"+rhs+expected_suffix
    # Total object refs in new_code: 3 (lhs) + 3 (rhs) + 1 (ret_val) = 7 refs -> +28 memory bytes.
    new_mem=len(new_code)+28
    result=bytearray(raw[:48]+new_code+raw[48+size:])
    struct.pack_into("<II",result,40,new_mem,len(new_code))
    return {index:bytes(result)}
