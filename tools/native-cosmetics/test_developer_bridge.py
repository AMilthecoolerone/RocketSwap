"""Offline bridge/privacy/expiry contracts. Never changes installed game files."""
from pathlib import Path
import http.client
import json
import tempfile
import time
import unittest
from unittest.mock import patch
import developer_bridge as bridge

ID='Epic|'+'a'*32

class BridgeTests(unittest.TestCase):
    def setUp(self):
        workspace=Path(__file__).resolve().parents[2]/'build/developer-title/tests'
        workspace.mkdir(parents=True,exist_ok=True)
        self.temp=tempfile.TemporaryDirectory(dir=workspace);self.addCleanup(self.temp.cleanup)
        self.root=Path(self.temp.name)
    def save(self,entries,fetched=100000):
        (self.root/'roster.json').write_text(json.dumps(dict(protocol=1,fetchedAtMs=fetched,roster=entries)))
    def test_exact_normalization(self):
        self.assertEqual(bridge.normalize('Epic|'+'A'*32+'|0'),ID)
        self.assertEqual(bridge.normalize('Steam|76561198000000000|0'),'Steam|76561198000000000')
        for value in ['Storm',ID+'/1',ID+'\n','Steam|12345678000000000','Steam|7656119800000000','Steam|76561198000000000|1','prefix'+ID]:self.assertEqual(bridge.normalize(value),'')
    def test_mixed_platform_roster_keeps_both_players(self):
        ids=[ID,'Steam|76561198000000000']
        (self.root/'roster.json').write_text(json.dumps(dict(protocol=2,fetchedAtMs=100000,
            roster=[dict(primaryId=value,expiresAtMs=190000,titleKey='qa',color='#123456',glowColor='#ABCDEF') for value in ids])))
        result=bridge.roster(self.root,110000)
        self.assertEqual(result.count('\tqa\t'),2)
        for value in ids:self.assertIn('35.0\t'+value+'\tqa\t123456\tABCDEF\n',result)
        self.assertEqual(bridge.roster(self.root,145001),'RSDEV2\n')
    def test_expiry_clipped_to_client_heartbeat(self):
        self.save([dict(primaryId=ID,expiresAtMs=190000)])
        self.assertEqual(bridge.roster(self.root,110000),'RSDEV1\n35.0\t'+ID+'\n')
        self.assertEqual(bridge.roster(self.root,145001),'RSDEV1\n')
        self.save([dict(primaryId=ID,expiresAtMs=110000)])
        self.assertEqual(bridge.roster(self.root,110000),'RSDEV1\n')
    def test_malformed_roster_cannot_grant_permanent_badge(self):
        for entries in [[dict(primaryId=ID,expiresAtMs=999999999)],
                        [dict(primaryId='name',expiresAtMs=120000)],
                        [dict(primaryId=ID,expiresAtMs=120000)]*65]:
            self.save(entries);self.assertEqual(bridge.roster(self.root,110000),'RSDEV1\n')
        (self.root/'roster.json').write_text('x'*16385)
        self.assertEqual(bridge.roster(self.root,110000),'RSDEV1\n')
    def test_special_titles_are_validated_and_have_finite_lease(self):
        for key in bridge.TITLE_KEYS:
            doc=dict(protocol=2,fetchedAtMs=100000,roster=[dict(primaryId=ID,expiresAtMs=190000,titleKey=key,color='#123456',glowColor='#ABCDEF')])
            (self.root/'roster.json').write_text(json.dumps(doc))
            self.assertEqual(bridge.roster(self.root,110000),'RSDEV2\n35.0\t'+ID+'\t'+key+'\t123456\tABCDEF\n')
            doc['roster'][0]['titleKey']='forged';(self.root/'roster.json').write_text(json.dumps(doc))
            self.assertEqual(bridge.roster(self.root,110000),'RSDEV2\n')
        doc['roster'][0]['titleKey']='qa';doc['roster'][0]['color']='<script>'
        (self.root/'roster.json').write_text(json.dumps(doc));self.assertEqual(bridge.roster(self.root,110000),'RSDEV2\n')
        doc['roster'][0]['color']='#123456';doc['roster']*=257
        (self.root/'roster.json').write_text(json.dumps(doc));self.assertEqual(bridge.roster(self.root,110000),'RSDEV2\n')
    def test_title_from_a_newer_version_hides_only_that_player(self):
        ids=['Steam|76561198000000000',ID,'Steam|76561198000000001']
        entries=[dict(primaryId=value,expiresAtMs=190000,titleKey=key,color='#123456',glowColor='#ABCDEF')
            for value,key in zip(ids,('qa','title_from_a_newer_version','supporter'))]
        (self.root/'roster.json').write_text(json.dumps(dict(protocol=2,fetchedAtMs=100000,roster=entries)))
        self.assertEqual(bridge.roster(self.root,110000),'RSDEV2\n'
            '35.0\t'+ids[0]+'\tqa\t123456\tABCDEF\n35.0\t'+ids[2]+'\tsupporter\t123456\tABCDEF\n')
        del entries[1]['titleKey']
        (self.root/'roster.json').write_text(json.dumps(dict(protocol=2,fetchedAtMs=100000,roster=entries)))
        self.assertEqual(bridge.roster(self.root,110000),'RSDEV2\n')
    def test_title_text_comes_from_the_list_and_bad_entries_hide_only_one_player(self):
        good=dict(expiresAtMs=190000,titleKey='never_seen_before',title="NEW TITLE (#1), IT'S-OK!",color='#123456',glowColor='#ABCDEF')
        ids=['Steam|7656119800000%04d'%i for i in range(300)]
        bad=[dict(title=''),dict(title='   '),dict(title='X'*33),dict(title='TAB\tHERE'),dict(title='LINE\nBREAK'),dict(title='END\n'),
            dict(title='CAF\u00c9'),dict(title=5),dict(primaryId='name'),dict(primaryId=ID),dict(color='<script>'),dict(glowColor=None),
            dict(expiresAtMs=999999999),dict(expiresAtMs='soon'),dict(expiresAtMs=100000)]
        def save(entries,fetched=100000):
            (self.root/'roster.json').write_text(json.dumps(dict(protocol=4,fetchedAtMs=fetched,roster=entries)))
            return bridge.roster(self.root,110000)
        entries=[good|dict(primaryId=ID)]+[good|dict(primaryId=ids[i])|change for i,change in enumerate(bad)]+[{},None,'x',good|dict(primaryId=ids[99])]
        line="\t123456\tABCDEF\tNEW TITLE (#1), IT'S-OK!\n"
        self.assertEqual(save(entries),'RSDEV3\n80.0\t'+ID+line+'80.0\t'+ids[99]+line)
        self.assertEqual(bridge.roster(self.root,190000),'RSDEV3\n')
        self.assertEqual(save('x'),'RSDEV3\n')
        longest=save([good|dict(primaryId='Epic|%032x'%i,title='X'*32) for i in range(300)])
        self.assertEqual(longest.count('\n'),257)
        self.assertLess(len(longest),32768)  # DeveloperTitle.as refuses anything longer.
    def test_a_title_stays_between_two_reads_of_the_server_list(self):
        entry=dict(primaryId=ID,expiresAtMs=580000,titleKey='qa',title='RS QA TESTER',color='#123456',glowColor='#ABCDEF')
        (self.root/'roster.json').write_text(json.dumps(dict(protocol=4,fetchedAtMs=100000,roster=[entry])))
        left=lambda now:[float(line.split('\t')[0]) for line in bridge.roster(self.root,now).split('\n')[1:-1]]
        # The game refuses more than 90 seconds, and asks again long before that.
        self.assertEqual([left(now) for now in (100000,280000,460000,550000,580000)],[[90],[90],[90],[30],[]])
        entry['expiresAtMs']=700001
        (self.root/'roster.json').write_text(json.dumps(dict(protocol=4,fetchedAtMs=100000,roster=[entry])))
        self.assertEqual(left(110000),[])
        entry['expiresAtMs']=700000
        (self.root/'roster.json').write_text(json.dumps(dict(protocol=4,fetchedAtMs=100000,roster=[entry])))
        self.assertEqual((left(579000),left(580001)),([1],[]))  # A list this old is not used.
    def crowd(self,count,fetched):
        ids=['Epic|%032x'%i for i in range(count)]
        (self.root/'roster.json').write_text(json.dumps(dict(protocol=4,fetchedAtMs=fetched,roster=[dict(primaryId=who,
            expiresAtMs=fetched+90000,titleKey='k'*64,title='"'*32,color='#123456',glowColor='#ABCDEF') for who in ids])))
        return ids
    def test_everyone_in_the_match_is_listed_however_long_the_list_is(self):
        ids=self.crowd(5000,100000)
        plain=bridge.roster(self.root,110000).split('\n')[1:-1]
        self.assertEqual([line.split('\t')[1] for line in plain],ids[:256])
        for start in range(0,5000,625):
            match=ids[start:start+8]
            text=bridge.roster(self.root,110000,{who:0 for who in [*match,'Steam|76561198000000000']})
            shown=[line.split('\t')[1] for line in text.split('\n')[1:-1]]
            self.assertEqual(shown[:8],match);self.assertEqual(len(set(shown)),256)
            self.assertLess(len(text),32768)  # DeveloperTitle.as refuses anything longer.
        self.assertEqual(bridge.roster(self.root,190000,{ids[4999]:0}),'RSDEV3\n')
        mixed=[None,'x',{},dict(primaryId=[1])]*100+json.loads((self.root/'roster.json').read_text())['roster'][-1:]
        self.assertEqual(len(bridge.title_text_lines(mixed,100000,110000,{ids[4999]:0})),1)
    def test_game_names_its_players_and_every_menu_gets_them(self):
        ids=self.crowd(2000,int(time.time()*1000));match=ids[1990:1998]
        server=bridge.Bridge(self.root,peer=lambda port:12345,port=0);server.start();self.port=server.server.server_address[1];self.addCleanup(server.close)
        def listed(players,watch=':watch'):
            started=time.monotonic()
            status,body=self.request('/rs-developers-v1',{'X-RSDeveloper-Account':'RocketSwap.DeveloperTitles.v2:send:'+ID+watch+players})
            self.assertEqual(status,200)
            return [line.split('\t')[1] for line in body.decode().split('\n') if line[:1].isdigit()],time.monotonic()-started
        self.assertNotIn(match[0],listed('','')[0])  # An older game script names nobody.
        shown,took=listed(';'+','.join([*match,'name','']))
        self.assertEqual(shown[:8],match);self.assertEqual(len(shown),256)
        self.assertLess(took,3)  # Someone new is answered at once, not after the 4-second wait.
        self.assertEqual(listed(';','')[0][:8],match)  # Another menu without a scoreboard.
        self.assertEqual(json.loads((self.root/'connected-game.json').read_text())['primaryId'],ID)
        self.assertGreater(listed(';'+','.join(match))[1],3)  # Nobody new: wait for a change as before.
        server.players={who:at-31 for who,at in server.players.items()}
        self.assertNotIn(match[0],listed(';','')[0])
        self.assertFalse(server.remember_players(['name','']))
        self.assertTrue(server.remember_players(ids[:300]));self.assertEqual(list(server.players),ids[172:300])
    def request(self,path,headers=None):
        connection=http.client.HTTPConnection('127.0.0.1',self.port,timeout=10)
        try:
            connection.request('GET',path,headers=headers or {});response=connection.getresponse()
            return response.status,response.read()
        finally:connection.close()
    def test_unknown_peer_cannot_read_or_register(self):
        server=bridge.Bridge(self.root,peer=lambda port:0,port=0);server.start();self.port=server.server.server_address[1];self.addCleanup(server.close)
        self.assertEqual(self.request('/rs-developers-v1?account='+ID)[0],403)
        self.assertFalse((self.root/'connected-game.json').exists())
        status=json.loads((self.root/'bridge-status.json').read_text())
        self.assertEqual(status['observedRequests'],1);self.assertEqual(status['rejectedPeerRequests'],1)
        self.assertEqual(status['gameOwnedPolls'],0)
    def test_game_owned_request_reports_only_connected_identity(self):
        now=int(time.time()*1000);self.save([dict(primaryId=ID,expiresAtMs=now+90000)],now)
        server=bridge.Bridge(self.root,peer=lambda port:12345,port=0);server.start();self.port=server.server.server_address[1];self.addCleanup(server.close)
        status,body=self.request('/rs-developers-v1?account=Epic%7C'+'a'*32)
        self.assertEqual(status,200);self.assertIn(ID.encode(),body)
        value=json.loads((self.root/'connected-game.json').read_text())
        self.assertEqual(value['primaryId'],ID);self.assertEqual(value['gameProcessId'],12345)
        self.assertNotIn('Discord',body.decode())
        status=json.loads((self.root/'bridge-status.json').read_text())
        self.assertEqual(status['observedRequests'],1);self.assertEqual(status['rejectedPeerRequests'],0)
        self.assertEqual(status['gameOwnedPolls'],1);self.assertEqual(status['servedRosterCount'],1)
        self.assertEqual(self.request('/arbitrary')[0],403)
    def test_native_http_header_reports_epic_account(self):
        server=bridge.Bridge(self.root,peer=lambda port:12345,port=0);server.start();self.port=server.server.server_address[1];self.addCleanup(server.close)
        status,_=self.request('/rs-developers-v1',{'X-RSDeveloper-Account':'RocketSwap.DeveloperTitles.v2:send:'+ID})
        self.assertEqual(status,200)
        self.assertEqual(json.loads((self.root/'connected-game.json').read_text())['primaryId'],ID)
    def test_lobby_choice_uses_existing_reader_and_preserves_roster_body(self):
        data=self.root/'userdata';profiles=data/'Profiles';profiles.mkdir(parents=True)
        (profiles/'lobby.json').write_text('{"Enabled":true,"ID":"MMBG_Woods"}')
        server=bridge.Bridge(data/'DeveloperTitles',peer=lambda port:12345,port=0)
        server.start();self.port=server.server.server_address[1];self.addCleanup(server.close)
        status,body=self.request('/rs-developers-v1')
        self.assertEqual(status,200)
        self.assertEqual(body,b'RSINS1\t0|0|stay|0|current|0|0|0\nRSLOBBY1\tMMBG_Woods\nRSDEV1\n')
    def test_port_is_outside_the_windows_dynamic_range(self):
        # Hyper-V/WSL/Docker reserve random blocks of 49152-65535 (WinError 10013).
        self.assertLess(bridge.PORT,49152)
        import developer_native_bridge
        self.assertEqual(developer_native_bridge.BRIDGE_PORT,bridge.PORT)
    def test_refused_listener_is_recorded(self):
        import socket
        holder=socket.socket();self.addCleanup(holder.close)
        holder.setsockopt(socket.SOL_SOCKET,socket.SO_EXCLUSIVEADDRUSE,1);holder.bind(('127.0.0.1',0));holder.listen()
        taken=holder.getsockname()[1]
        with self.assertRaises(OSError) as raised:bridge.Bridge(self.root,port=taken).start()
        bridge.write_failure(self.root,raised.exception,port=taken)
        status=json.loads((self.root/'bridge-status.json').read_text())
        self.assertFalse(status['listenerReady']);self.assertEqual(status['port'],taken)
        self.assertTrue(status['winerror'] or status['errno']);self.assertGreater(status['observedAtMs'],0)
        server=bridge.Bridge(self.root,peer=lambda port:0,port=0);server.start();self.addCleanup(server.close)
        status=json.loads((self.root/'bridge-status.json').read_text())
        self.assertTrue(status['listenerReady']);self.assertEqual(status['port'],server.server.server_address[1])
    def test_unsupported_title_package_is_recorded_until_prepared(self):
        import native_avatar
        state=self.root/'NativeAvatar';status=self.root/'DeveloperTitles'/'prepare-status.json'
        native_avatar.title_package_status(state,'GFxShell_SF.upk','b'*64)
        value=json.loads(status.read_text())
        self.assertFalse(value['supported']);self.assertEqual(value['package'],'GFxShell_SF.upk')
        native_avatar.title_package_status(state)
        value=json.loads(status.read_text())
        self.assertTrue(value['supported']);self.assertNotIn('package',value)
    def test_helper_failure_reason_names_the_file_without_its_folder(self):
        import native_avatar
        from types import SimpleNamespace
        args=SimpleNamespace(restore=True,import_car=None,inventory=False,ping=False,underglow=True,
                             wheel_trim=False,custom_cars=False,appearance=False)
        missing=FileNotFoundError(2,'No such file or directory','D:/Games/rocketleague/TAGame/CookedPCConsole/Startup.upk')
        reason=native_avatar.failure_reason(missing,args)
        self.assertEqual(reason,'stage=restore session=underglow reason=FileNotFoundError errno=2 file=Startup.upk')
        self.assertNotIn('Games',reason)
        args.restore=False;args.underglow=False
        other=native_avatar.failure_reason(ValueError('The game package changed while the portrait was prepared'),args)
        self.assertEqual(other,'stage=prepare session=avatar reason=ValueError detail=The game package changed while the portrait was prepared')
    def test_optional_status_failure_does_not_block_viewer(self):
        server=bridge.Bridge(self.root,peer=lambda port:12345,port=0)
        with patch.object(server,'write_status',side_effect=OSError('status file locked')):
            server.start();self.port=server.server.server_address[1];self.addCleanup(server.close)
            status,body=self.request('/rs-developers-v1')
        self.assertEqual(status,200);self.assertEqual(body,b'RSINS1\t0|0|stay|0|current|0|0|0\nRSDEV1\n')

if __name__=='__main__':unittest.main()
