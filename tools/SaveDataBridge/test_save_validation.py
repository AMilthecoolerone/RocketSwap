import os
from pathlib import Path
import struct
import tempfile
import unittest
from unittest.mock import patch

import spawn_item as s
from test_game_preset_slots import fixture
from nixwrap.save_file import _validation as v

def envelope(decrypted):
    encrypted=s.aes_encrypt(bytes(decrypted))
    return struct.pack('<II',len(encrypted),s.crc32(encrypted))+encrypted

def unsupported_save(path):
    # Same intact envelope and legacy header shape as the incident, with no
    # private player data and no rule depending on a particular account/file.
    path.write_bytes(envelope(struct.pack('<IIiiii',0xF005BA11,114,90,-1,18,1869760098)+b'legacy header'.ljust(64,b'\0')))

class SaveValidationTests(unittest.TestCase):
    def setUp(self):
        self.temp=tempfile.TemporaryDirectory();self.addCleanup(self.temp.cleanup)
        self.path=Path(self.temp.name)/'玩家.save';fixture(self.path)
        self.good=self.path.read_bytes();self.dec=bytearray(s.aes_decrypt(self.good[8:]))

    def assert_problem(self,raw,outcome='invalid_data'):
        self.path.write_bytes(raw)
        with self.assertRaises(v.SaveProblem) as caught:s.parse_savedata(self.path)
        self.assertEqual(caught.exception.outcome,outcome)
        self.assertNotIn(str(self.path),str(caught.exception))
        self.assertNotIn('unpack_from',str(caught.exception))
        self.assertEqual(self.path.read_bytes(),raw)
        return caught.exception

    def test_intact_unsupported_header_is_rejected_before_its_false_length(self):
        unsupported_save(self.path);raw=self.path.read_bytes()
        self.assertEqual(self.assert_problem(raw,'unsupported_format').stage,'layout')
        with self.assertRaises(v.SaveProblem):s.read_envelope(self.path)

    def test_short_truncated_unaligned_and_failed_checksums_are_refused(self):
        for raw in (b'',b'1234',self.good[:-1],struct.pack('<II',15,0)+b'x'*15,self.good[:4]+b'\0'*4+self.good[8:]):
            with self.subTest(size=len(raw)):self.assert_problem(raw)
        self.path.write_bytes(self.good[:4]+b'\0'*4+self.good[8:])
        with self.assertRaises(v.SaveProblem):s.parse_savedata(self.path,check_crc=False)

    def test_negative_and_huge_data_lengths_and_table_counts_are_bounded(self):
        for length in (-1,0,0x7FFFFFFF):
            dec=bytearray(self.dec);struct.pack_into('<i',dec,20,length);self.assert_problem(envelope(dec))
        end=24+struct.unpack_from('<i',self.dec,20)[0]-4
        for count in (-1,0x7FFFFFFF):
            dec=bytearray(self.dec);struct.pack_into('<i',dec,end,count);self.assert_problem(envelope(dec))

    def test_invalid_strings_object_positions_and_inventory_references_are_refused(self):
        dec=bytearray(self.dec);struct.pack_into('<i',dec,28,0x7FFFFFFF);self.assert_problem(envelope(dec))
        end=24+struct.unpack_from('<i',self.dec,20)[0]-4
        _,at=s.read_ue3(self.dec,end+4)
        dec=bytearray(self.dec);struct.pack_into('<I',dec,at,len(dec)*2);self.assert_problem(envelope(dec))
        # OnlineProducts is initially empty. An impossible count is rejected
        # before an allocation or element loop, regardless of property order.
        cursor=28
        while True:
            name,at=s.read_ue3(self.dec,cursor);tag,at=s.read_ue3(self.dec,at);length=struct.unpack_from('<i',self.dec,at)[0]
            if name=='OnlineProducts':break
            _,cursor=s._parse_value(self.dec,at+8,tag,length)
        dec=bytearray(self.dec);struct.pack_into('<i',dec,at+8,0x7FFFFFFF);self.assert_problem(envelope(dec))
        # The profile's equipped reference must stay inside the object table.
        _,at=s.read_ue3(self.dec,end+4);position=struct.unpack_from('<I',self.dec,at)[0];cursor=24+position
        while True:
            name,at=s.read_ue3(self.dec,cursor);tag,at=s.read_ue3(self.dec,at);length=struct.unpack_from('<i',self.dec,at)[0]
            if name=='EquippedLoadoutSet':break
            _,cursor=s._parse_value(self.dec,at+8,tag,length)
        dec=bytearray(self.dec);struct.pack_into('<i',dec,at+8,999999);self.assert_problem(envelope(dec))

    def test_bounded_string_array_and_recursive_parser_entrypoints(self):
        strings=s.write_ue3('First')+s.write_ue3('Last value')
        self.assertEqual(s._parse_value(struct.pack('<i',2)+strings,0,'ArrayProperty',4+len(strings))[0],['First','Last value'])
        for data in (b'',struct.pack('<i',-0x7FFFFFFF),struct.pack('<i',99999999)):
            with self.assertRaises(v.SaveProblem):s.read_ue3(data,0)
        with self.assertRaises(v.SaveProblem):s._parse_value(struct.pack('<i',-1),0,'ArrayProperty',4)
        with self.assertRaises(v.SaveProblem):s._parse_value(b'\0'*8,20000000,'QWordProperty',8)
        nested=s.write_ue3('Type')*100+s.write_ue3('None')
        with self.assertRaises(v.SaveProblem):s.parse_property_stream(nested,0)

    def test_engine_8_bit_strings_are_not_utf8(self):
        # FString archives widen each byte, independent of the Windows locale.
        for raw,text in ((b'Andr\xe9','Andr\xe9'),(b'\xc3\xa9','\xc3\xa9'),(b'\x80\xff','\x80\xff')):
            with self.subTest(raw=raw):
                encoded=struct.pack('<i',len(raw)+1)+raw+b'\0'
                self.assertEqual(s.read_ue3(encoded,0),(text,len(encoded)))
                self.assertEqual(s.write_ue3(text),encoded)

    def test_wide_strings_and_ucs2_code_units_round_trip_without_replacement(self):
        for text in ('Player \u73a9\u5bb6','Player \U0001f680','\ud83d'):
            with self.subTest(text=repr(text)):
                raw=text.encode('utf-16-le',errors='surrogatepass')+b'\0\0'
                encoded=struct.pack('<i',-len(raw)//2)+raw
                self.assertEqual(s.read_ue3(encoded,0),(text,len(encoded)))
                self.assertEqual(s.write_ue3(text),encoded)

    def test_accented_profile_can_be_selected_prepared_and_cleaned_without_changing_text(self):
        import json
        import car_preset
        import save_profiles
        import session_recovery
        header,data,table=s.read_envelope(self.path)
        # Replace an ASCII root property with a real engine-encoded 8-bit value.
        name=b'Andr\xe9';text=struct.pack('<i',len(name)+1)+name+b'\0'
        from test_game_preset_slots import prop
        extra=prop('PlayerName','StrProperty',text)
        data[4:4]=extra
        table=[(kind,pos+len(extra),index) for kind,pos,index in table]
        car_preset.write_envelope(self.path,header,data,table)
        root=Path(self.temp.name)/'RocketSwapRS';root.mkdir()
        (root/'spawned-local-products.json').write_text(json.dumps([s.local_product_document(4284,3,123456,1234)]))
        with patch.dict(os.environ,LOCALAPPDATA=self.temp.name),patch.object(session_recovery,'game_running',return_value=False):
            self.assertEqual(save_profiles.select([self.path]),self.path)
            self.assertEqual(session_recovery.prepare_session(self.path)['prepared'],1)
            self.assertEqual(session_recovery.restore_inventory(root,self.path),1)
        self.assertEqual(s.parse_savedata(self.path)['properties']['PlayerName'],'Andr\xe9')
        self.assertIn(extra,v.read_save(self.path).data)

    def test_string_encoding_support_does_not_relax_bounds_or_terminators(self):
        for raw in (struct.pack('<i',2)+b'\xe9',struct.pack('<i',2)+b'\xe9x',
                    struct.pack('<i',-2)+b'\x3d\xd8\0',struct.pack('<i',-2)+b'\x3d\xd8xx'):
            with self.subTest(raw=raw),self.assertRaises(v.SaveProblem):s.read_ue3(raw,0)

    def test_content_cache_never_reuses_same_size_same_timestamp_changed_data(self):
        first=s.parse_savedata(self.path);stamp=self.path.stat()
        dec=bytearray(self.dec);at=28
        while True:
            name,next_at=s.read_ue3(dec,at);tag,tag_at=s.read_ue3(dec,next_at);length=struct.unpack_from('<i',dec,tag_at)[0]
            if name=='Credits':struct.pack_into('<i',dec,tag_at+8,12501);break
            _,at=s._parse_value(dec,tag_at+8,tag,length)
        self.path.write_bytes(envelope(dec));os.utime(self.path,ns=(stamp.st_atime_ns,stamp.st_mtime_ns))
        self.assertEqual(s.parse_savedata(self.path)['properties']['Credits'],12501)
        first['properties']['Credits']=0
        self.assertEqual(s.parse_savedata(self.path)['properties']['Credits'],12501)

    def test_commit_revalidation_refuses_replacement_or_changed_content(self):
        snapshot=v.read_save(self.path)
        other=self.path.with_name('replacement.save');other.write_bytes(self.good);os.replace(other,self.path)
        with self.assertRaises(v.SaveProblem):snapshot.revalidate()

    def test_missing_or_locked_source_is_temporary_and_never_mutated(self):
        with patch.object(Path,'open',side_effect=PermissionError(13, 'Read blocked')):
            result=v.probe_save(self.path)
        self.assertEqual(result['outcome'],'temporarily_unavailable')
        evidence = result['error'].evidence
        self.assertEqual((evidence['ioStep'], evidence['errno'], evidence['attempts']), ('open', 13, 3))
        self.assertEqual(self.path.read_bytes(),self.good)

if __name__=='__main__':unittest.main()
