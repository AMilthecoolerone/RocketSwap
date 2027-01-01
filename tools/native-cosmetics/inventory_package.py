"""A local HTTP reward inbox. The official WebSocket and its checks stay stock."""
from dataclasses import replace
import hashlib
from pathlib import Path
import struct
import rl_upk_editor as editor
import native_avatar as avatar
from underglow_package import Code, Script, bytes_code, ref, integer, number, cat, call, native, context, value

STOCK = '860325bd64cbbfd9094c21518f19ff20058a6d06544cb58f9b91353d0f88094d'
LOCAL_DROP_INSTANCE_PREFIX = '525344524f500001'
SUPPORTED_STOCK = frozenset({
    STOCK,
    '9f91e50889c3a069cb01fff3d3a537887c9272e29047cbac09cff11798238c24',
    'ce6ae0c552a0bd481c4ce53b85879be5e6198c6a38e1048d84e231e3ef83dac8',
    '2838fcea34f608273c1c5b74459e77fd35941f7a1bd027727270aae089a4147d',
})


class InventoryPackageError(ValueError):
    def __init__(self, message, stage, observed_hash):
        super().__init__(message)
        self.technical_reason = f'stage={stage} package=ProjectX.upk observed_sha256={observed_hash}'


def supported_stock_hash(source):
    current = avatar.digest(source)
    if current not in SUPPORTED_STOCK:
        raise InventoryPackageError('Update RocketSwap for this game build before spawning items.',
                                    'inventory_stock_check', current)
    return current


HASHES = {
    'SendMessage': {
        '7cc696629d5506db3b468c890716c9ec3f04060fb4627bd6cab8d7ceb0f00552',
        'e084262edcdf1da935c90f220fa1d48e6a5f4a85234bd698a7bf95dba0974e50',
        'dd22c456706632287efbcce6a0f7b43ca50e913322a99593e981814bc96f452a',
    },
    'HandleWebSocketConnect': {
        '4c53f525655c54e68bccc20ce947add81a03b8dc4c95e4c6c3d6be2f2d91c15d',
        'c377034d3412fa686bf9f2e42545f60d6eab15fe573a81f592be08e4da88e820',
        'e67265c1d6d504ade5ac07832c644cbe275da1b0d26d88834e5f7120a3adde3c',
    },
    'Dispose': {
        '3c3604d70d575ea805127cdabba94414c1d33f4922ff55b8193faa083a75c600',
        'a37032d08d592c8006771366422e3f9257e0d69f7abccaa6380d4f34a14ce583',
        '5dad85fcb97e60bfb6b2037dea69d588a38e4fa6ef0d2e961e5046e2b6c920b7',
    },
    'SendPingMessage': {
        '02956fc48f2ab8c3f5c6a7bf64e9b23ccaf6de5c180ffdce1f53a94dc97eed44',
        '50fe0bcea61be42c68c71688d7393c2eb971ae644fa00bd2632735c40a9adc0e',
        '772a24cf337d1dadd33b6e89636b0f969cc3cf006f7a5042322950dbd7ccbddc',
    },
    'GetNickname': {
        'bd8b970db6e4a34d22f247cd6f8a99b9a18c5cd300dd28d677b3ea893a41cfb1',
        'efcec1b1510f07ed04b0eb2144ae9a70e3401647efeff3efbb7b4301b23e1dd5',
        'b7c727b10b207da027619343be83d363991d009baab09f6b14caaf8ae0c462cd',
    },
}


def changes(p, capability, shop_enabled=False):
    paths={p.resolve_object_path(i):i for i in range(1,len(p.exports)+1)}
    names={n.name:i for i,n in enumerate(p.names)}
    def field(name):return ref(1,paths['PsyNetConnection_X.'+name])
    def text(s):return bytes_code(b'\x1f'+s.encode('ascii')+b'\0')
    def checked(name):
        index=paths['PsyNetConnection_X.'+name];raw=p.object_data(p.exports[index-1])
        if hashlib.sha256(raw).hexdigest() not in HASHES[name]:raise ValueError('Unsupported inventory transport function: '+name)
        return index,raw
    def replacement(raw, code):
        size=struct.unpack_from('<I',raw,44)[0]
        result=bytearray(raw[:48]+code.data+raw[48+size:]);struct.pack_into('<II',result,40,code.memory,len(code.data));return bytes(result)
    def prefix(raw, addition, jumps=()):
        memory,size=struct.unpack_from('<II',raw,40);old=bytearray(raw[48:48+size])
        for pos in jumps:struct.pack_into('<H',old,pos,struct.unpack_from('<H',old,pos)[0]+addition.memory)
        return replacement(raw,Code(addition.data+old,addition.memory+memory))
    result={}
    # These empty records have no reference in any live serialized object.
    # Their numerical byte patterns occur only in obsolete, unreachable cooked
    # payload and (11279) another object's NetIndex, never in a property/script.
    # Whole-package build identity is also checked before this function runs.
    def _is_empty_rec(idx):
        if idx < 1 or idx > len(p.exports): return False
        e=p.exports[idx-1]
        return (e.class_index==e.super_index==e.outer_index==e.archetype_index==e.serial_size==e.serial_offset==e.object_flags==0
                and not e.net_objects and p.resolve_name(e.object_name)=='None')
    poll,local=(18872,11279) if _is_empty_rec(18872) else (15856,11279)
    live_ranges=[(e.serial_offset,e.serial_offset+e.serial_size) for e in p.exports if e.serial_size]
    starts={a for a,b in live_ranges}
    for index in (poll,local):
        e=p.exports[index-1]
        if not(e.class_index==e.super_index==e.outer_index==e.archetype_index==e.serial_size==e.serial_offset==e.object_flags==0 and not e.net_objects and p.resolve_name(e.object_name)=='None'):
            raise ValueError('The inventory helper record is no longer empty')
        at=0;pattern=struct.pack('<i',index)
        while True:
            at=p.file_bytes.find(pattern,at)
            if at<0:break
            if at<p.summary.total_header_size or (at not in starts and any(a<=at<b for a,b in live_ranges)):
                raise ValueError('The inventory helper record is referenced')
            at+=1
    source,raw=checked('SendPingMessage');message=paths['PsyNetConnection_X.SendPingMessage.Message']
    cls=paths['PsyNetConnection_X'];class_raw=bytearray(p.object_data(p.exports[cls-1]))
    if struct.unpack_from('<i',class_raw,16)[0]!=source:raise ValueError('Unknown connection child layout')
    poll_name='TickSocket'
    p.exports[poll-1]=replace(p.exports[source-1],table_index=poll-1,object_name=editor.FNameRef(names[poll_name],0),export_flags=0)
    p.exports[local-1]=replace(p.exports[message-1],table_index=local-1,outer_index=poll,export_flags=0)
    local_raw=bytearray(p.object_data(p.exports[message-1]));struct.pack_into('<i',local_raw,0,-1)
    result[local]=bytes(local_raw)
    struct.pack_into('<i',class_raw,16,poll)
    count=struct.unpack_from('<i',class_raw,50)[0]
    if count!=63 or struct.unpack_from('<iii',class_raw,54)!=(names['SendPingMessage'],0,source):
        raise ValueError('Unknown connection function map')
    end=54+count*12
    class_raw[end:end]=struct.pack('<iii',names[poll_name],0,poll)
    struct.pack_into('<i',class_raw,50,count+1);result[cls]=bytes(class_raw)
    local_ref=ref(0x2b,local)
    header=lambda msg:context(msg,ref(1,paths['PsyNetMessage_X.Headers']),paths['PsyNetMessage_X.Headers'])
    def set_header(msg,key,val):return value(context(header(msg),call(-572,text(key),text(val))))
    def http_send(msg):return context(field('HttpMessenger'),call(paths['PsyNetMessengerHttp_X.SendMessage'],msg),paths['PsyNetMessengerHttp_X.SendMessage.ReturnValue'])
    script=Script()
    script.unless(native(0xce,field('HttpMessenger'),bytes_code(b'\x2a')),'end')
    script.unless(bytes_code(b'\x2d')+field('bPerConConnected'),'end')
    # Copy the verified stock allocation expression, remapping only its local.
    allocate=bytes_code(b'\x0f')+local_ref+bytes_code(b'\x11\x0b\x0b\x0b')+ref(0x20,paths['PsyNetMessage_X'])+bytes_code(b'\x0b')
    script.add(allocate)
    script.add(set_header(local_ref,'PsyService','RocketSwap/InventoryPoll 1'))
    script.add(set_header(local_ref,'PsyInventoryToken',capability))
    script.add(value(http_send(local_ref)))
    script.mark('end');script.add(bytes_code(b'\x04\x0b\x4c'))
    fn=bytearray(replacement(raw,script.finish()));struct.pack_into('<i',fn,0,-1);struct.pack_into('<i',fn,12,source);struct.pack_into('<i',fn,24,local)
    fn[-8:]=struct.pack('<ii',names[poll_name],0)
    struct.pack_into('<Q',fn,len(fn)-16,struct.unpack_from('<Q',fn,len(fn)-16)[0]&~0x800)
    result[poll]=bytes(fn)
    # Existing timer API: same delegate layout as ClearAuthDisabledError.
    delegate=bytes_code(b'\x43'+struct.pack('<ii',names[poll_name],0))+Code(struct.pack('<i',0),8)
    # ClassContext differs from ObjectContext by 0x12,0, and its class operand.
    def static_timer(fn,*args):
        body=call(paths['Timers_X.'+fn],delegate,*args)
        return bytes_code(b'\x5e\x12\x00')+ref(0x20,paths['Timers_X'])+Code(struct.pack('<HiB',body.memory,0,0),11)+body
    index,r=checked('HandleWebSocketConnect');result[index]=prefix(r,static_timer('Set',number(1.0),bytes_code(b'\x27')))
    index,r=checked('Dispose');result[index]=prefix(r,static_timer('Clear'),(47,))
    # Acknowledgements for our inbox never enter the official WebSocket.
    # Only add purchase/blueprint interception when Fake Credits or Fake
    # Tournament Credits were enabled at launch so disabled sessions stay stock.
    index,r=checked('SendMessage');param=ref(0x2b,paths['PsyNetConnection_X.SendMessage.Message'])
    reply=context(header(param),call(-570,text('PsyResponseID')),-1164)
    start=Script()
    if shop_enabled:
        service_hdr=context(header(param),call(-570,text('PsyService')),-1164)
        start.unless(native(0xcc,native(0x80,reply,integer(8)),text('RSLocal_')),'check_purchase')
        start.unless(native(0xce,field('HttpMessenger'),bytes_code(b'\x2a')),'stock')
        start.add(set_header(param,'PsyService','RocketSwap/InventoryAck 1'))
        start.add(set_header(param,'PsyInventoryToken',capability))
        start.add(bytes_code(b'\x04')+value(http_send(param)))
        # Intercept ALL purchase and blueprint-build RPCs (Item Shop, Bundles,
        # Tournament Cups, Rocket Pass Premium/Tiers, Blueprints, MTX) so none
        # can ever reach the official PsyNet WebSocket while Fake Credits are on.
        start.mark('check_purchase')
        start.unless(native(0x9b,native(0xd1,service_hdr,text('Purchase'),bytes_code(b'\x28'),bytes_code(b'\x27'),integer(-1)),integer(-1)),'check_blueprint')
        start.jump('intercept_purchase')
        start.mark('check_blueprint')
        start.unless(native(0x9b,native(0xd1,service_hdr,text('BuildBlueprint'),bytes_code(b'\x28'),bytes_code(b'\x27'),integer(-1)),integer(-1)),'check_unlock')
        start.mark('intercept_purchase')
        # Fail closed: if HttpMessenger is unavailable, drop the purchase
        # (return None) instead of letting it fall through to the WebSocket.
        start.unless(native(0xce,field('HttpMessenger'),bytes_code(b'\x2a')),'drop_purchase')
        start.add(value(context(header(param),call(-567,field('Headers')))))
        start.add(value(context(header(param),call(-567,value(context(field('PsyNet'),ref(1,paths['PsyNet_X.Headers']),paths['PsyNet_X.Headers']))))))
        start.add(set_header(param,'PsyInventoryToken',capability))
        start.add(bytes_code(b'\x04')+value(http_send(param)))
        start.mark('drop_purchase')
        start.add(bytes_code(b'\x04\x2a'))
    else:
        start.unless(native(0xce,field('HttpMessenger'),bytes_code(b'\x2a')),'stock')
        start.unless(native(0xcc,native(0x80,reply,integer(8)),text('RSLocal_')),'check_unlock')
        start.add(set_header(param,'PsyService','RocketSwap/InventoryAck 1'))
        start.add(set_header(param,'PsyInventoryToken',capability))
        start.add(bytes_code(b'\x04')+value(http_send(param)))
    # Spawned Drop unlocks (tagged with RocketSwap's dedicated drop instance
    # prefix) route through the local HTTP relay while real Psyonix Drops
    # (including modern 128-bit GUIDs with non-zero UpperBits) stay on the
    # untouched official WebSocket.
    start.mark('check_unlock')
    start.unless(native(0xce,field('HttpMessenger'),bytes_code(b'\x2a')),'stock')
    service_hdr=context(header(param),call(-570,text('PsyService')),-1164)
    start.unless(native(0xcc,native(0x80,service_hdr,integer(24)),text('Products/UnlockContainer')),'stock')
    unlock_body=value(context(param,call(paths['PsyNetMessage_X.GetBodyText']),paths['PsyNetMessage_X.GetBodyText.ReturnValue']))
    start.unless(native(0x9b,native(0xd1,unlock_body,text(LOCAL_DROP_INSTANCE_PREFIX),bytes_code(b'\x28'),bytes_code(b'\x27'),integer(-1)),integer(-1)),'stock')
    start.add(value(context(header(param),call(-567,field('Headers')))))
    start.add(value(context(header(param),call(-567,value(context(field('PsyNet'),ref(1,paths['PsyNet_X.Headers']),paths['PsyNet_X.Headers']))))))
    start.add(set_header(param,'PsyInventoryToken',capability))
    start.add(bytes_code(b'\x04')+value(http_send(param)))
    start.mark('stock');result[index]=prefix(r,start.finish(),(1,51))
    # Passively mirror container drop tables to TitleProxyHost after Rocket League
    # finishes processing them. Real shop/crate catalogues and wallet responses are
    # mirrored only when Fake Credits or Fake Tournament Credits are enabled.
    recv_idx=paths.get('PsyNetConnection_X.ReceiveMessage')
    if recv_idx is not None:
        recv_raw=p.object_data(p.exports[recv_idx-1])
        recv_mem,recv_sz=struct.unpack_from('<II',recv_raw,40)
        recv_stock=recv_raw[48:48+recv_sz]
        if recv_stock.endswith(b'\x04\x0b\x4c'):
            msg_param=ref(0x2b,paths['PsyNetConnection_X.ReceiveMessage.Message'])
            body_text=value(context(msg_param,call(paths['PsyNetMessage_X.GetBodyText']),paths['PsyNetMessage_X.GetBodyText.ReturnValue']))
            recv_s=Script()
            recv_s.unless(native(0xce,field('HttpMessenger'),bytes_code(b'\x2a')),'recv_done')
            # The game replaces its item list with the official inventory after
            # login and on later reloads. Report those replies so TitleProxyHost
            # sends spawned items afterwards. XPInfoResponse is only requested
            # once the startup inventory has been applied. Messages that name a
            # service are requests, including our own item delivery.
            recv_header=lambda name:context(header(msg_param),call(-570,text(name)),-1164)
            contains=lambda needle:native(0x9b,native(0xd1,body_text,text(needle),bytes_code(b'\x28'),bytes_code(b'\x28'),integer(-1)),integer(-1))
            recv_s.unless(native(0xcc,recv_header('PsyService'),text('')),'check_cache')
            recv_s.unless(contains('"XPInfoResponse"'),'check_inventory')
            recv_s.jump('inventory_reply')
            recv_s.mark('check_inventory')
            recv_s.unless(contains('"ProductData"'),'check_cache')
            recv_s.mark('inventory_reply')
            recv_s.add(set_header(msg_param,'PsyInventorySync','1'))
            recv_s.mark('check_cache')
            if shop_enabled:
                recv_s.unless(native(0x9b,native(0xd1,body_text,text('ShopItemCostID'),bytes_code(b'\x28'),bytes_code(b'\x28'),integer(-1)),integer(-1)),'check_wallet')
                recv_s.jump('send_cache')
                recv_s.mark('check_wallet')
                recv_s.unless(native(0x9b,native(0xd1,body_text,text('"Currencies"'),bytes_code(b'\x28'),bytes_code(b'\x28'),integer(-1)),integer(-1)),'check_tour_id')
                recv_s.jump('send_cache')
                recv_s.mark('check_tour_id')
                recv_s.unless(native(0x9b,native(0xd1,body_text,text('"TournamentCurrencyID"'),bytes_code(b'\x28'),bytes_code(b'\x28'),integer(-1)),integer(-1)),'check_drops')
                recv_s.mark('send_cache')
                recv_s.add(set_header(msg_param,'PsyService','RocketSwap/ShopCache 1'))
                recv_s.add(set_header(msg_param,'PsyInventoryToken',capability))
                recv_s.add(value(http_send(msg_param)))
                recv_s.jump('recv_done')
                recv_s.mark('check_drops')
            recv_s.unless(native(0x9b,native(0xd1,body_text,text('ContainerDrops'),bytes_code(b'\x28'),bytes_code(b'\x28'),integer(-1)),integer(-1)),'check_sync')
            recv_s.add(set_header(msg_param,'PsyService','RocketSwap/DropCache 1'))
            recv_s.add(set_header(msg_param,'PsyInventoryToken',capability))
            recv_s.add(value(http_send(msg_param)))
            recv_s.jump('recv_done')
            recv_s.mark('check_sync')
            recv_s.unless(native(0xcc,recv_header('PsyInventorySync'),text('1')),'recv_done')
            recv_s.add(set_header(msg_param,'PsyService','RocketSwap/InventorySync 1'))
            recv_s.add(set_header(msg_param,'PsyInventoryToken',capability))
            recv_s.add(value(http_send(msg_param)))
            recv_s.mark('recv_done');recv_s.add(bytes_code(b'\x04\x0b\x4c'))
            extra=recv_s.finish(recv_mem-3)
            recv_out=bytearray(recv_raw[:48]+recv_stock[:-3]+extra.data+recv_raw[48+recv_sz:])
            struct.pack_into('<II',recv_out,40,recv_mem-3+extra.memory,recv_sz-3+len(extra.data))
            result[recv_idx]=bytes(recv_out)
    # Return OnlinePlayer.PlayerName from LocalPlayer_X.GetNickname when non-empty
    # so live lobby name changes propagate into ?Name= on server travel (server-sided)
    # without dropping the active PsyNet party connection.
    nick_idx=paths.get('LocalPlayer_X.GetNickname')
    if nick_idx is not None:
        nick_raw=p.object_data(p.exports[nick_idx-1])
        if hashlib.sha256(nick_raw).hexdigest() in HASHES['GetNickname']:
            online_player=ref(1,paths['LocalPlayer_X.OnlinePlayer'])
            player_name=value(context(
                online_player,
                ref(1,paths['OnlinePlayer_X.PlayerName']),
                paths['OnlinePlayer_X.PlayerName'],
            ))
            nick=Script()
            nick.unless(native(0xce,online_player,bytes_code(b'\x2a')),'stock')
            nick.unless(native(0xcc,player_name,text('')),'use_player_name')
            nick.unless(bytes_code(b'\x28'),'stock')
            nick.mark('use_player_name')
            nick.add(bytes_code(b'\x04')+player_name)
            nick.mark('stock')
            result[nick_idx]=prefix(nick_raw,nick.finish(),(65,171))
    return result


def build(source,target,keys,capability,work,developer=False,shop_enabled=False):
    supported_stock_hash(source)
    provider=editor.DecryptionProvider(str(keys));plain=work/'inventory.plain';editor.unpack_package(str(source),str(plain),provider)
    p=editor.parse_decrypted_package(plain);edits=changes(p,capability,shop_enabled=shop_enabled)
    if developer:
        import developer_native_bridge
        bridge=developer_native_bridge.changes(p)
        if edits.keys() & bridge.keys():raise ValueError('Developer and inventory bridge records overlap.')
        edits.update(bridge)
    data=bytearray(p.file_bytes)
    for index,raw in edits.items():
        item=p.exports[index-1];item.serial_offset=len(data);item.serial_size=len(raw);data+=raw
    table=b''.join(editor.serialize_export_entry(e,p.summary) for e in p.exports)
    if len(table)!=p.summary.depends_offset-p.summary.export_offset:raise ValueError('Inventory package loader layout changed')
    data[p.summary.export_offset:p.summary.depends_offset]=table
    avatar.write_package(source,target,data,provider);checked=work/'inventory.checked';editor.unpack_package(str(target),str(checked),provider)
    if checked.read_bytes()!=bytes(data):raise ValueError('Inventory package roundtrip failed')
    return len(edits)
