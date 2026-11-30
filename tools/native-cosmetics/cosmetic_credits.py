"""Static wallet display. The failing live notification hook is not installed."""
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
