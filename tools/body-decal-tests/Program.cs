using System.Collections;
using System.Reflection;
using System.Security.Cryptography;
using System.Drawing;
using System.Text.Json;

if(args[0]=="--profile"){
 var protectedAssembly=Assembly.LoadFrom(Path.GetFullPath(args[1]));
 var profileType=protectedAssembly.GetTypes().Single(t=>t.Name=="BodyProfile");
 const string data="{\"Package\":\"car.upk\",\"Mesh\":\"mesh\",\"Diffuse\":\"diffuse\",\"Chassis\":\"chassis\",\"Mask\":\"mask\",\"Roles\":[0,1]}";
 var restored=JsonSerializer.Deserialize(data,profileType) ?? throw new Exception("Profile failed to deserialize");
 using var roundtrip=JsonDocument.Parse(JsonSerializer.Serialize(restored,profileType));
 foreach(string field in new[]{"Package","Mesh","Diffuse","Chassis","Mask"}){
  using var profileOriginal=JsonDocument.Parse(data);
  if(roundtrip.RootElement.GetProperty(field).GetString()!=profileOriginal.RootElement.GetProperty(field).GetString())throw new Exception("Protected profile contract changed: "+field);
 }
 if(roundtrip.RootElement.GetProperty("Roles").GetArrayLength()!=2)throw new Exception("Protected profile roles changed");
 Console.WriteLine("PASS: protected Garage profile JSON serialization and constructor bindings.");return;
}

const BindingFlags flags=BindingFlags.Public|BindingFlags.NonPublic|BindingFlags.Static|BindingFlags.Instance;
var assembly=Assembly.Load("RocketSwap.Textures");
var patcher=assembly.GetType("RocketSwap.Textures.DecalPatcher",true)!;
var policy=assembly.GetType("RocketSwap.Textures.BodyDecalPolicy",true)!;
object Call(string method,params object?[] args)=>patcher.GetMethod(method,flags)!.Invoke(null,args)!;
object Get(object value,string name)=>value.GetType().GetField(name,flags)!.GetValue(value)!;
void Check(bool ok,string message){if(!ok)throw new Exception(message);}
string Hash(string file){using var stream=File.OpenRead(file);return Convert.ToHexString(SHA256.HashData(stream));}
string PrefixHash(string file,long length){
 using var stream=File.OpenRead(file);using var hash=IncrementalHash.CreateHash(HashAlgorithmName.SHA256);
 var buffer=new byte[1024*1024];
 while(length>0){int count=stream.Read(buffer,0,(int)Math.Min(buffer.Length,length));Check(count>0,"Cache prefix truncated");hash.AppendData(buffer,0,count);length-=count;}
 return Convert.ToHexString(hash.GetHashAndReset());
}
string cooked=Path.GetFullPath(args[0]);
if(args[1]=="--inspect"){
 foreach(var target in new[]{(23,"Body_Octane_SF.upk"),(403,"Body_MuscleCar_SF.upk"),(404,"Body_Scarab_SF.upk")}){
  var package=Call("DecompressUpk",File.ReadAllBytes(Path.Combine(cooked,target.Item2)),null);
  var found=((IEnumerable)Call("ParseBulkDataSafe",Get(package,"Item1"),cooked)).Cast<object>().ToArray();
  if(target.Item1==23 && !found.Any(t=>(string)Get(t,"ExportName")=="Pepe_Body_D")){package=Call("DecompressUpk",File.ReadAllBytes(Path.Combine(cooked,"Startup.upk")),null);found=((IEnumerable)Call("ParseBulkDataSafe",Get(package,"Item1"),cooked)).Cast<object>().ToArray();}
  Console.WriteLine(target.Item1+": "+string.Join(",",found.Select(t=>(string)Get(t,"ExportName")).Where(n=>n.Contains("BlankSkin",StringComparison.OrdinalIgnoreCase)||n.EndsWith("_D",StringComparison.OrdinalIgnoreCase))));
 }
 return;
}
string root=Path.GetFullPath(args[1]);
var workspace=new DirectoryInfo(AppContext.BaseDirectory);
while(workspace is not null && !File.Exists(Path.Combine(workspace.FullName,"CMakeLists.txt")))workspace=workspace.Parent;
Check(workspace is not null && root.StartsWith(Path.Combine(workspace.FullName,"build")+Path.DirectorySeparatorChar,StringComparison.OrdinalIgnoreCase),"Fixture must stay under workspace/build");
Directory.CreateDirectory(root);
int bodyId=args.FirstOrDefault(a=>a.StartsWith("--body=")) is string bodyFlag?int.Parse(bodyFlag[7..]):4284;
var info=bodyId switch {
 23=>("Body_Octane_SF.upk",new[]{"Pepe_Body_D","Pepe_Body_BlankSkin","Chasis_Pepe_D"}),
 403=>("Body_MuscleCar_SF.upk",new[]{"MuscleCar_Body_D","MuscleCar_BlankSkin","MuscleCar_Chassis_D"}),
 404=>("Body_Scarab_SF.upk",new[]{"Scarab_Body00_D","Body_Scarab_BlankSkin_RGB","Body_Scarab_Chasis00_D"}),
 _=>("body_grain_SF.upk",new[]{"Body_Grain_D","Body_Grain_BlankSkin","Chassis_Grain_D"})};
var entries=new List<object>();
foreach(string archive in args.Skip(2).Where(a=>!a.StartsWith("--"))){
 var parsed=((IEnumerable)Call("ParseZipAll",File.ReadAllBytes(archive))).Cast<object>().ToArray();Check(parsed.Length>0,"No variants imported");
 object entry=policy.GetMethod("Normalize",flags)!.Invoke(null,new object[]{parsed[0],bodyId})!;
 Check((int)Get(entry,"BodyId")==bodyId&&(int?)Get(entry,"SkinId")==0,"Pack retained a real decal target");
 var fields=(IDictionary)Get(entry,"Fields");Check(fields.Contains("diffuse")&&!fields.Contains("skin"),"Artwork not routed to body diffuse");
 if(Path.GetFileName(archive).Contains("Ken"))Check(fields.Contains("chassisdiffuse"),"Extensionless Ken chassis texture was lost");
 entries.Add(entry);
}
string body=Path.Combine(cooked,info.Item1);
var decoded=Call("DecompressUpk",File.ReadAllBytes(body),null);var raw=(byte[])Get(decoded,"Item1");
var textures=((IEnumerable)Call("ParseBulkDataSafe",raw,cooked)).Cast<object>().ToArray();
if(bodyId==23&&!textures.Any(t=>(string)Get(t,"ExportName")==info.Item2[0])){
 body=Path.Combine(cooked,"Startup.upk");decoded=Call("DecompressUpk",File.ReadAllBytes(body),null);raw=(byte[])Get(decoded,"Item1");textures=((IEnumerable)Call("ParseBulkDataSafe",raw,cooked)).Cast<object>().ToArray();
}
string original=Hash(body);var named=info.Item2;
var owned=textures.Where(t=>named.Contains((string)Get(t,"ExportName"))).ToArray();Check(owned.Length==3,"Fennec body/chassis/default mask unavailable");
var files=owned.Select(t=>(string)Get(t,"TfcName")+".tfc").Distinct().Append(Path.GetFileName(body)).ToArray();
string stage=Path.Combine(root,"CookedPCConsole"),backup=Path.Combine(root,"Backup");Directory.CreateDirectory(stage);
foreach(string file in files)File.Copy(Path.Combine(cooked,file),Path.Combine(stage,file),true);
var before=files.ToDictionary(f=>f,f=>Hash(Path.Combine(stage,f)));
var lengths=files.ToDictionary(f=>f,f=>new FileInfo(Path.Combine(stage,f)).Length);
foreach(var entry in entries){
 var result=(IDictionary)Call("ApplyDecal",entry,stage,backup,null);Check(result["ok"] is true,"Body decal failed: "+result["error"]);
 Check((int)result["skin_id"]! ==0,"Applied a named decal");
 var exports=((IEnumerable)result["patched_exports"]!).Cast<string>().ToArray();Check(exports.Contains(named[0]),"Body diffuse was not patched");
 Check(exports.Contains(named[1]),"Default paint was not neutralized");
 if(((IDictionary)Get(entry,"Fields")).Contains("chassisdiffuse"))Check(exports.Contains(named[2]),"Chassis diffuse was not patched");
 var after=Call("DecompressUpk",File.ReadAllBytes(Path.Combine(stage,Path.GetFileName(body))),null);
 foreach(var file in files.Where(f=>f.EndsWith(".tfc"))){
  Check(new FileInfo(Path.Combine(stage,file)).Length>lengths[file],"Isolated mips were not appended");
  Check(PrefixHash(Path.Combine(stage,file),lengths[file])==before[file],"Shared stock cache bytes changed: "+file);
 }
 Check(!Directory.GetFiles(backup,"*_tfc.bin").Any(),"Stock cache range was overwritten");
 var isolated=((IEnumerable)Call("ParseBulkDataSafe",Get(after,"Item1"),stage)).Cast<object>().Where(t=>exports.Contains((string)Get(t,"ExportName")));
 foreach(var texture in isolated)foreach(var mip in ((IEnumerable)Get(texture,"Mips")).Cast<object>()){
  if((int)Get(mip,"InlineOffset")<0)Check((long)Get(mip,"TfcOff")>=lengths[(string)Get(texture,"TfcName")+".tfc"],"No Decal still uses a shared mip range");
 }
 Check(((byte[])Get(decoded,"Item2")).SequenceEqual((byte[])Get(after,"Item2")),"Package identity/header template changed");
 var afterRaw=(byte[])Get(after,"Item1");Check(afterRaw.Length==raw.Length,"Package object layout changed");
 var allowed=new bool[raw.Length];
 void Allow(int offset,int length){if(offset>=0)Array.Fill(allowed,true,offset,length);}
 foreach(var texture in owned)foreach(var mip in ((IEnumerable)Get(texture,"Mips")).Cast<object>()){
  int inline=(int)Get(mip,"InlineOffset");
  if(inline>=0)Allow(inline,(int)Get(mip,"DiskSize"));
  else{Allow((int)Get(mip,"Off64Abs"),(bool)Get(mip,"LegacyOffset")?4:8);Allow((int)Get(mip,"MSizeAbs"),4);}
 }
 for(int i=0;i<raw.Length;i++)Check(allowed[i]||raw[i]==afterRaw[i],"Non-texture object/material bytes changed at "+i);
 var images=(IDictionary)Call("ExportGarageTextures",Path.Combine(stage,Path.GetFileName(body)),stage,Path.Combine(root,"exported"),new[]{named[1]});
 Check(images.Contains(named[1]),"Default mask mip could not be decoded");
 using(var bitmap=new Bitmap((string)images[named[1]]!)){
  for(int y=0;y<bitmap.Height;y+=Math.Max(1,bitmap.Height/17))for(int x=0;x<bitmap.Width;x+=Math.Max(1,bitmap.Width/17)){
   var color=bitmap.GetPixel(x,y);Check(color.R<4&&color.G<4&&color.B<4,"Paint mask still changes imported artwork");
  }
 }
 var restored=(IDictionary)Call("RestoreDecal",stage,backup,null);Check(restored["ok"] is true,"Body decal restoration failed");
 foreach(var file in files)Check(Hash(Path.Combine(stage,file))==before[file],"Restored bytes differ: "+file);
}
Check(Hash(body)==original,"Installed game package changed");
Console.WriteLine("PASS BodyID "+bodyId+": SkinID 0 body/chassis/default mask use isolated appended mips; all original cache bytes and decal aliases preserved; non-texture objects unchanged; exact restore; source files untouched.");
