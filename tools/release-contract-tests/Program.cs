using System.Reflection;
using System.Text.Json;
var assembly = Assembly.LoadFrom(Path.GetFullPath(args[0]));
var type = assembly.GetTypes().Single(t => t.GetProperty("Target") != null && t.GetProperty("Before") != null && t.GetProperty("After") != null);
var value = JsonSerializer.Deserialize("{\"Target\":\"test\",\"Before\":\"before\",\"After\":\"after\"}", type)!;
if ((string)type.GetProperty("Target")!.GetValue(value)! != "test") throw new Exception("Snapshot contract changed");
Console.WriteLine("PASS: reward recovery JSON contract survives packaging.");
