using System.Security.Cryptography;
using System.Text;

namespace RocketSwapRedirect;

internal static partial class EncryptedPackageLayout
{
    // Car respawns read TeamPaint, outside PRI's online-product restore loop.
    // As _Types_TA.GetLoadoutPaint does, take finish IDs from Products: the
    // legacy Loadout_TA.TeamPaint finish fields can still contain Glossy.
    private static byte[] ApplyPaintFinishRespawn(byte[] bytes, IReadOnlyList<byte[]> keys)
    {
        Layout layout=Read(bytes,keys);
        int summary=12;SkipString(bytes,ref summary);
        int nameCount=Read32(bytes,summary+4), exportCount=Read32(bytes,summary+12), importCount=Read32(bytes,summary+20);
        int cursor=0;var names=new List<string>();
        for(int i=0;i<nameCount;i++){
            int length=Read32(layout.Plain,cursor);cursor+=4;
            int size=length<0?checked(-length*2):length;RequireRange(layout.Plain.Length,cursor,size);
            names.Add(length<0?Encoding.Unicode.GetString(layout.Plain,cursor,Math.Max(0,size-2)):
                Encoding.Latin1.GetString(layout.Plain,cursor,Math.Max(0,size-1)));
            cursor=checked(cursor+size+8);
        }
        var exports=new List<TitleExport>();cursor=Read32(bytes,summary+16)-layout.NameOffset;
        for(int i=0;i<exportCount;i++){
            exports.Add(new(Read32(layout.Plain,cursor+8),names[Read32(layout.Plain,cursor+12)],
                Read32(layout.Plain,cursor+32),Read64(layout.Plain,cursor+36),cursor));
            int generations=Read32(layout.Plain,cursor+48);
            if(generations<0 || generations>1000000)throw new InvalidDataException("Invalid finish export table.");
            cursor=checked(cursor+72+generations*4);
        }
        int Find(string name,int outer=0){
            var matches=exports.Select((e,i)=>(e,i)).Where(x=>x.e.Name==name && x.e.Outer==outer).ToArray();
            if(matches.Length!=1)throw new InvalidDataException("Unsupported paint-finish symbol: "+name);
            return matches[0].i+1;
        }
        var imports=new List<(int Outer,string Name)>();cursor=Read32(bytes,summary+24)-layout.NameOffset;
        for(int i=0;i<importCount;i++,cursor+=28)
            imports.Add((Read32(layout.Plain,cursor+16),names[Read32(layout.Plain,cursor+20)]));
        string PathOf(int index,int depth=0){
            if(index==0 || index < -imports.Count || index>exports.Count || depth>32)throw new InvalidDataException("Invalid finish import.");
            var item=index<0?imports[-index-1]:(exports[index-1].Outer,exports[index-1].Name);
            return item.Outer==0?item.Name:PathOf(item.Outer,depth+1)+"."+item.Name;
        }
        int Imported(string path)=>Enumerable.Range(1,imports.Count).Select(i=>-i).Single(i=>PathOf(i)==path);
        int car=Find("Car_TA"), init=Find("UpdateTeamLoadout",car), pri=Find("PRI_TA"),
            controller=Find("PlayerControllerBase_TA"), player=Find("LocalPlayer_TA"), profile=Find("ProfileLoadoutSave_TA"),
            paintStruct=Find("LoadoutTeamPaint",Find("_Types_TA")), loadout=Find("Loadout_TA"), set=Find("LoadoutSet_TA");
        var export=exports[init-1];
        int containing=layout.Chunks.FindIndex(c=>export.Offset>=c.LogicalOffset && export.Offset+export.Size<=c.LogicalOffset+c.LogicalSize);
        if(containing<0)throw new InvalidDataException("Paint initializer crosses a compression boundary.");
        byte[] function=InflateTitleChunk(layout,containing).AsSpan(checked((int)(export.Offset-layout.Chunks[containing].LogicalOffset)),export.Size).ToArray();
        // This exact initializer is from the supported game build. Preserve
        // its original branches and metadata; insert only before SetLoadout and its material application.
        const string stockHex="E7F8F8A8F8F8A8F8F8A8A838561738571CE3F8FFFF16161F624C6F61646F75745365743D28001638542D018D400000161F2900161F5052493F2E4172654C6F61646F75747353657428293D28001638545E190101763C00000A00DEE10000001B301200000000000016161F2900161F5465616D5061696E742E625365743D28001638542D35460700004D07000000000176400000161F290016211A6D0000000000004816071D0184842D018D400000182500F25E190101763C00000A00DEE10000001B301200000000000016281616182100F22D35460700004D0700000000017640000028161604280F2BD84000005E1A383A35490700004D0700000000017640000035E6940000E79400000000190001763C000009008EE0000000018EE000000779025E120020124200000A0083400000002D02834000000F354F0700005007000000012BD84000005E354F0700003C09000000001A383A35490700004D07000000000176400000120020166400000900C16300000002C16300000F01764000005E1200209500000049007E000000001C800000005E1A383A35490700004D07000000000176400000120020166400000900C16300000002C16300001606E2035E190001883C00005C0000000000001C6A3E00005E1A383A35490700004D0700000000017640000035E4940000E59400000001190001763C000009008DE0000000018DE00000160F354F0700005007000000012BD84000005E12002057E70000C2003DE70000001C41E700005E354F0700005007000000001A383A35490700004D0700000000017640000035E6940000E79400000001190001763C000009008EE0000000018EE000005E1A383A35490700004D0700000000017640000035E4940000E59400000001190001763C000009008DE0000000018DE0000048161CCB4000002BD8400000165E190001883C0000130000000000001C663D00000176400000164200584000005A4800000000000017160427043AD94000004C";
        byte[] stock=Convert.FromHexString(stockHex);
        const int diskInsertion=670, addedAt=994;
        TitleCode Raw(params byte[] data)=>new(data,data.Length);
        TitleCode Join(params TitleCode[] parts)=>new(parts.SelectMany(p=>p.Bytes).ToArray(),parts.Sum(p=>p.MemorySize));
        TitleCode Ref(int index)=>new(BitConverter.GetBytes(index),8);
        TitleCode Field(int index)=>Join(Raw(1),Ref(index));
        TitleCode Call(int index,params TitleCode[] args)=>Join(Raw(0x1c),Ref(index),Join(args),Raw(0x16));
        TitleCode Context(TitleCode obj,int result,TitleCode expression)=>Join(Raw(0x5e,0x19,0),obj,
            Raw(BitConverter.GetBytes(checked((ushort)expression.MemorySize))),Ref(result),Raw(0),expression);
        TitleCode Cast(int type,TitleCode expression)=>Join(Raw(0x2e),Ref(type),expression);
        var chunks=new List<TitleCode>();var guards=new List<(int Index,int Destination)>();int memory=addedAt;
        void Add(TitleCode code){chunks.Add(code);memory+=code.MemorySize;}
        int Guard(TitleCode condition){int i=chunks.Count;Add(Join(Raw(7,0,0),condition));return i;}
        void UntilEnd(TitleCode condition)=>guards.Add((Guard(condition),-1));
        TitleCode Present(TitleCode value)=>Join(Raw(0xce),value,Raw(0x2a,0x16));
        var carPri=Field(Find("PRI",Find("Vehicle_TA")));
        UntilEnd(Present(carPri));
        UntilEnd(Context(carPri,Find("ReturnValue",Find("IsLocalPlayerPRI",pri)),Call(Find("IsLocalPlayerPRI",pri))));
        // Free Play can have no PRI.Team. GetLoadoutTeamIndex already handles
        // that case using the preview team; a HasTeam guard drops that loadout.
        UntilEnd(Context(carPri,Find("ReturnValue",Find("AreLoadoutsSet",pri)),Call(Find("AreLoadoutsSet",pri))));
        var indexValue=Call(Find("GetLoadoutTeamIndex",car));
        UntilEnd(Join(Raw(0xf2),Join(Raw(0x5e,0x12,0),Join(Raw(0x20),Ref(car)),
            Raw(BitConverter.GetBytes((ushort)10)),Ref(Find("bUseDefaultLoadout",car)),Raw(0),
            Join(Raw(0x2d,0x02),Ref(Find("bUseDefaultLoadout",car)))),Raw(0x28,0x16)));
        var localController=Cast(controller,Call(Imported("Engine.Actor.GetALocalPlayerController")));
        UntilEnd(Present(localController));
        int getLocal=Find("GetLocalPlayer",controller);
        var localPlayer=Context(localController,Find("ReturnValue",getLocal),Call(getLocal));
        UntilEnd(Present(localPlayer));
        int getProfile=Find("GetProfileObject",player);
        var saved=Cast(profile,Context(localPlayer,Find("ReturnValue",getProfile),Call(getProfile,Join(Raw(0x20),Ref(profile)))));
        UntilEnd(Present(saved));
        int equippedField=Find("EquippedLoadoutSet",profile);
        var equipped=Context(saved,equippedField,Field(equippedField));UntilEnd(Present(equipped));
        int loadoutsField=Find("Loadouts",set);
        var selected=Context(equipped,loadoutsField,Join(Raw(0x1a),indexValue,Field(loadoutsField)));
        UntilEnd(Present(selected));
        int savedProducts=Find("Products",loadout);
        foreach(string name in new[]{"TeamFinishID","CustomFinishID"}){
            int slot=name=="TeamFinishID"?7:12;
            int member=Find(name,paintStruct);
            var value=Context(selected,savedProducts,Join(Raw(0x57,0,0,0x1d),
                Raw(BitConverter.GetBytes(slot)),Field(savedProducts)));
            int skip=Guard(Join(Raw(0x97),value,Raw(0x25,0x16)));
            var target=Join(Raw(0x35),Ref(member),Ref(paintStruct),Raw(0,1),Field(Find("TeamPaint",car)));
            Add(Join(Raw(0x0f),target,value));
            var products=Join(Raw(0x35),Ref(Find("Products",Find("ClientLoadoutData",Find("_Types_TA")))),
                Ref(Find("ClientLoadoutData",Find("_Types_TA"))),Raw(0,1),Raw(0x2b),Ref(Find("ModifiedLoadout",init)));
            var element=Join(Raw(0x57,0,0,0x1d),Raw(BitConverter.GetBytes(slot)),products);
            Add(Join(Raw(0x0f),element,value));guards.Add((skip,memory));
        }
        foreach(var (i,destination) in guards)
            BitConverter.GetBytes(checked((ushort)(destination<0?memory:destination))).CopyTo(chunks[i].Bytes,1);
        var addition=Join(chunks.ToArray());
        byte[] script=stock[..diskInsertion].Concat(addition.Bytes).Concat(stock[diskInsertion..]).ToArray();
        if(function.Length==67+script.Length && Read32(function,40)==1088+addition.MemorySize &&
            Read32(function,44)==script.Length && function.AsSpan(48,script.Length).SequenceEqual(script))return bytes;
        // Migrate only exact earlier RocketSwap scripts: the obsolete finish
        // source and the short-lived team-only correction. Unknown mods fail.
        bool Earlier(int length,int memorySize,int scriptSize,string hash)=>
            function.Length==length && Read32(function,40)==memorySize && Read32(function,44)==scriptSize &&
            Convert.ToHexString(SHA256.HashData(function.AsSpan(48,scriptSize))).Equals(hash,StringComparison.Ordinal);
        if(Earlier(1971,2908,1904,"37DCA42AF403B7212C30EBAD74B355B3542FB4D6F41CCD6284D28F3CF9D07B13") ||
            Earlier(1947,2836,1880,"5943223E41D863CF2B4DF8747EF55837D1E6057BA0538C252069A1A91EB127AA")){
            function=function[..48].Concat(stock).Concat(function[^19..]).ToArray();
            Write32(function,40,1088);Write32(function,44,stock.Length);
        }
        if(function.Length!=799 || Read32(function,40)!=1088 || Read32(function,44)!=stock.Length ||
            !function.AsSpan(48,stock.Length).SequenceEqual(stock))
            throw new InvalidDataException("The game's paint-finish initializer is unsupported. No game file was changed.");
        byte[] replacement=new byte[function.Length+addition.Bytes.Length];function.AsSpan(0,48).CopyTo(replacement);
        Write32(replacement,40,1088+addition.MemorySize);Write32(replacement,44,script.Length);
        script.CopyTo(replacement,48);function.AsSpan(48+stock.Length).CopyTo(replacement.AsSpan(48+script.Length));
        int last=layout.Chunks.Count-1;var lastChunk=layout.Chunks[last];byte[] payload=AppendTitleChunk(layout,last,replacement);
        byte[] header=(byte[])layout.Plain.Clone();Write32(header,export.TableEntry+32,replacement.Length);
        Write64(header,export.TableEntry+36,lastChunk.LogicalOffset+lastChunk.LogicalSize);
        int entry=layout.TableOffset+4+last*layout.Width;Write32(header,entry+8,lastChunk.LogicalSize+replacement.Length);Write32(header,entry+20,payload.Length);
        using var aes=Aes.Create();aes.Key=layout.Key;using var output=new MemoryStream();
        output.Write(bytes.AsSpan(0,layout.NameOffset));output.Write(aes.EncryptEcb(header,PaddingMode.None));
        output.Write(bytes.AsSpan(layout.GapStart,checked((int)lastChunk.DiskOffset)-layout.GapStart));output.Write(payload);
        byte[] result=output.ToArray();var verified=Read(result,keys);RequireCompatible(layout,verified);ValidatePayloads(verified);return result;
    }
}
