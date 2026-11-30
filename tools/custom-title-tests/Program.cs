using System.Reflection;
using System.Runtime.Loader;
using Newtonsoft.Json;
using Newtonsoft.Json.Linq;
const BindingFlags flags = BindingFlags.Public | BindingFlags.NonPublic | BindingFlags.Static | BindingFlags.Instance;
var path = Path.GetFullPath(args[0]);
AssemblyLoadContext.Default.Resolving += (_, name) => { var file=Path.Combine(Path.GetDirectoryName(path)!,name.Name+".dll");return File.Exists(file)?AssemblyLoadContext.Default.LoadFromAssemblyPath(file):null; };
var assembly = Assembly.LoadFrom(path);
var configType=assembly.GetTypes().Single(t=>t.GetProperty("CustomTitles",flags)!=null && t.GetProperty("Titles",flags)!=null);
var rewrite=assembly.GetTypes().SelectMany(t=>t.GetMethods(flags)).Single(m=>m.ReturnType==typeof(bool) && m.GetParameters().Select(p=>p.ParameterType).SequenceEqual(new[]{typeof(string),configType,typeof(string).MakeByRefType(),typeof(int).MakeByRefType()}));
object Config(JObject value)=>JsonConvert.DeserializeObject(value.ToString(),configType)!;
string Rewrite(string json,JObject config,out int changed) {
 object[] values={json,Config(config),null!,0};rewrite.Invoke(null,values);changed=(int)values[3];return (string)values[2];
}
void Check(bool condition,string message){if(!condition)throw new Exception(message);}
string first="RS_Custom_00112233445566778899aabbccddeeff",second="RS_Custom_ffeeddccbbaa99887766554433221100";
JObject Definition(string id,string text,string color,string glow)=>new(){["SourceId"]=id,["VisualId"]="custom-spawn",["VisualText"]=text,["VisualColor"]=color,["VisualGlow"]=glow};
var custom=new JObject{["CustomTitles"]=new JArray(Definition(first,"Custom & <title>","#AEF7FF","#43AFFF"),Definition(second,"Grüße", "#FF3D57","#FF001E"))};
var baseline=JObject.Parse("""{"PlayerTitleConfig":{"Class":"PlayerTitleConfig_TA","Categories":[{"ID":"Default","Color":"FFFFFF","GlowColor":"000000","keep":true}],"Titles":[{"ID":"Veteran","Text":"Veteran","Category":"Default","SortPriority":14,"extra":true}]},"Unrelated":{"keep":[1,2,3]}}""");
string json=Rewrite(baseline.ToString(),custom,out var changes);Check(changes>0,"Custom catalog not extended");
var root=JObject.Parse(json);var titles=(JArray)root["PlayerTitleConfig"]!["Titles"]!;var categories=(JArray)root["PlayerTitleConfig"]!["Categories"]!;
Check(titles.Count==3 && JToken.DeepEquals(titles[0],baseline["PlayerTitleConfig"]!["Titles"]![0]),"Existing title changed");
Check(JToken.DeepEquals(root["Unrelated"],baseline["Unrelated"]),"Unrelated catalog changed");
foreach(var def in ((JArray)custom["CustomTitles"]!).OfType<JObject>()) {
 var entry=titles.OfType<JObject>().Single(t=>t.Value<string>("ID")==def.Value<string>("SourceId"));
 var category=categories.OfType<JObject>().Single(c=>c.Value<string>("ID")==entry.Value<string>("Category"));
 Check(entry.Value<string>("Text")==def.Value<string>("VisualText"),"Custom text or Unicode changed");
 Check(category.Value<string>("Color")==def.Value<string>("VisualColor")![1..] && category.Value<string>("GlowColor")==def.Value<string>("VisualGlow")![1..],"Custom category styling missing");
}
Rewrite(json,custom,out changes);Check(changes==0,"Repeated catalog download duplicates custom titles");
var restarted=JObject.Parse(custom.ToString());string restartJson=Rewrite(baseline.ToString(),restarted,out _);Check(JToken.DeepEquals(JObject.Parse(restartJson),root),"Restarted definitions changed");
var withSwap=(JObject)custom.DeepClone();withSwap["Titles"]=new JArray(new JObject{["SourceId"]="Veteran",["VisualId"]=first,["VisualText"]="stale",["VisualColor"]="#FFFFFF"});
var swapped=JObject.Parse(Rewrite(baseline.ToString(),withSwap,out _));var veteran=((JArray)swapped["PlayerTitleConfig"]!["Titles"]!).OfType<JObject>().Single(t=>t.Value<string>("ID")=="Veteran");Check(veteran.Value<string>("Text")=="Custom & <title>","Swapping to a spawned custom title did not use its catalog definition");
var repeated=new JObject{["CustomTitles"]=new JArray(Definition(first,"Duplicate","#FFFFFF","#000000"),Definition(first,"Duplicate","#FFFFFF","#000000"))};var dedup=JObject.Parse(Rewrite(baseline.ToString(),repeated,out _));Check(((JArray)dedup["PlayerTitleConfig"]!["Titles"]!).Count==2,"Identical definitions duplicated");
foreach(var bad in new[]{Definition("Veteran","Oops","#FFFFFF","#000000"),Definition(first,"\t","#FFFFFF","#000000"),Definition(first,new string('x',33),"#FFFFFF","#000000"),Definition(first,"Bad\u0080","#FFFFFF","#000000"),Definition(first,"Oops","not-hex","#000000")}) {
 bool rejected=false;try{Rewrite(baseline.ToString(),new JObject{["CustomTitles"]=new JArray(bad)},out _);}catch(TargetInvocationException e) when(e.InnerException is ArgumentException){rejected=true;}Check(rejected,"Unsafe custom definition accepted");
}
var conflict=new JObject{["CustomTitles"]=new JArray(Definition(first,"One","#FFFFFF","#000000"),Definition(first,"Two","#FFFFFF","#000000"))};bool conflictRejected=false;try{Rewrite(baseline.ToString(),conflict,out _);}catch(TargetInvocationException e)when(e.InnerException is InvalidOperationException){conflictRejected=true;}Check(conflictRejected,"Conflicting custom IDs accepted");
Console.WriteLine("PASS: distinct custom IDs, Unicode/text, category colors/glow, idempotence, restart persistence, real title preservation, custom swaps, duplicate/conflict handling, invalid definition rejection.");
