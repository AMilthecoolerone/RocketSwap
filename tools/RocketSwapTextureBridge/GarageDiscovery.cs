using System.Diagnostics;
using System.Text.Json;
using System.Text.RegularExpressions;

namespace RocketSwap.Textures;

internal static class GarageDiscovery
{
    // System.Text.Json binds this cached profile through constructor parameter
    // names. Keep the entire contract stable in protected release helpers.
    [System.Reflection.Obfuscation(Exclude = true, ApplyToMembers = true)]
    internal sealed record BodyProfile(string Package, string Mesh, string Diffuse, string Chassis, string Mask, int[] Roles);

    internal static string Run(string exporter, string packages, params string[] args)
    {
        var start=new ProcessStartInfo(exporter){UseShellExecute=false,CreateNoWindow=true,RedirectStandardOutput=true,RedirectStandardError=true};
        foreach(var arg in args)start.ArgumentList.Add(arg);
        start.ArgumentList.Add("-game=rocketleague");start.ArgumentList.Add("-path="+packages);
        using var process=Process.Start(start) ?? throw new IOException("Garage helper unavailable. [RS-G01]");
        var stdout=process.StandardOutput.ReadToEndAsync();var stderr=process.StandardError.ReadToEndAsync();
        if(!process.WaitForExit(45000)){process.Kill(true);throw new IOException("Garage discovery timed out. [RS-G01]");}
        Task.WaitAll(stdout,stderr);
        return stdout.Result;
    }

    internal static string[] Objects(string listing,string type) => Regex.Matches(listing,@"(?m)^\s*\d+\s+[A-Fa-f0-9]+\s+[A-Fa-f0-9]+\s+"+Regex.Escape(type)+@"\s+(\S+)\s*$")
        .Select(m=>m.Groups[1].Value).Distinct(StringComparer.OrdinalIgnoreCase).ToArray();

    internal static string CatalogPackage(string catalogDir,int bodyId)
    {
        using var catalog=JsonDocument.Parse(File.ReadAllText(Path.Combine(catalogDir,"bodies_catalog.json")));
        foreach(var body in catalog.RootElement.GetProperty("bodies").EnumerateArray())
            if(body.GetProperty("id").GetString()==bodyId.ToString()){
                string package=body.GetProperty("body_upk").GetString()!;
                if(Path.GetFileName(package)!=package)throw new InvalidDataException("Invalid catalog package.");
                return package;
            }
        throw new InvalidDataException("Car is missing from the installed catalog. [RS-G04]");
    }

    internal static BodyProfile Discover(string exporter,string packages,string package)
    {
        string listing=Run(exporter,packages,"-list",package);
        var meshes=Objects(listing,"SkeletalMesh");
        string stem=Path.GetFileNameWithoutExtension(package).Replace("_SF","",StringComparison.OrdinalIgnoreCase);
        string? mesh=meshes.FirstOrDefault(n=>n.Equals(stem+"_SK",StringComparison.OrdinalIgnoreCase));
        mesh ??= meshes.Length==1?meshes[0]:null;
        if(mesh==null)throw new InvalidDataException("This car needs a model mapping. [RS-G05]");
        string dump=Run(exporter,packages,"-dump","-noanim",package,mesh);
        var refs=Regex.Matches(dump,@"Materials\[(\d+)\] = Material(?:InstanceConstant|3)'([^']+)'");
        if(refs.Count==0)throw new InvalidDataException("This car's materials could not be resolved. [RS-G05]");
        var roles=new int[refs.Count];string diffuse="",chassis="",mask="";
        foreach(Match reference in refs){
            int slot=int.Parse(reference.Groups[1].Value);
            if(slot>=roles.Length)throw new InvalidDataException("Invalid material slots. [RS-G05]");
            string material=reference.Groups[2].Value.Split('.').Last();
            string materialDump=Run(exporter,packages,"-dump","-noanim",package,material);
            var parameters=Regex.Matches(materialDump,@"ParameterValue = Texture2D'[^']*\.([^'.]+)'\s+ParameterName = (\w+)")
                .GroupBy(m=>m.Groups[2].Value,StringComparer.OrdinalIgnoreCase)
                .ToDictionary(g=>g.Key,g=>g.Last().Groups[1].Value,StringComparer.OrdinalIgnoreCase);
            string texture=parameters.GetValueOrDefault("Diffuse",parameters.GetValueOrDefault("BaseColor",""));
            if(parameters.TryGetValue("Skin",out var skin)){
                if(diffuse.Length>0 && diffuse!=texture)throw new InvalidDataException("This car needs multiple paint materials. [RS-G05]");
                roles[slot]=1;diffuse=texture;mask=skin;
            }else if(material.Contains("windshield",StringComparison.OrdinalIgnoreCase)||material.Contains("glass",StringComparison.OrdinalIgnoreCase))roles[slot]=4;
            else if(material.Contains("trim",StringComparison.OrdinalIgnoreCase))roles[slot]=3;
            else if(texture.Length>0){
                if(chassis.Length>0 && chassis!=texture)throw new InvalidDataException("This car needs multiple chassis materials. [RS-G05]");
                roles[slot]=0;chassis=texture;
            }else throw new InvalidDataException("This car has an unsupported material. [RS-G05]");
        }
        if(diffuse.Length==0||mask.Length==0)throw new InvalidDataException("This car's paint materials are unavailable. [RS-G05]");
        if(chassis.Length==0)chassis=diffuse;
        return new(package,mesh,diffuse,chassis,mask,roles);
    }

    internal static (string Package,string Texture) Decal(string catalogDir,int bodyId,int decalId,string exporter,string packages,string cooked)
    {
        using var bodies=JsonDocument.Parse(File.ReadAllText(Path.Combine(catalogDir,"bodies_catalog.json")));
        string bodyName=bodies.RootElement.GetProperty("bodies").EnumerateArray().First(b=>b.GetProperty("id").GetString()==bodyId.ToString()).GetProperty("name").GetString()!;
        using var catalog=JsonDocument.Parse(File.ReadAllText(Path.Combine(catalogDir,"skins_catalog.json")));
        foreach(var car in catalog.RootElement.GetProperty("cars").EnumerateObject()){
            if(!car.Name.Equals(bodyName,StringComparison.OrdinalIgnoreCase))continue;
            foreach(var skin in car.Value.GetProperty("skins").EnumerateArray()){
                if(skin.GetProperty("id").GetString()!=decalId.ToString())continue;
                if(skin.TryGetProperty("universal",out var universal)&&universal.GetBoolean())
                    throw new InvalidDataException("This decal needs animated-material support. [RS-G06]");
                string package=skin.GetProperty("skin_upk").GetString()!;
                if(Path.GetFileName(package)!=package)throw new InvalidDataException("Invalid decal package.");
                string target=Path.Combine(packages,package),source=Path.Combine(cooked,package);
                if(!File.Exists(target)||File.GetLastWriteTimeUtc(target)<File.GetLastWriteTimeUtc(source))DecalPatcher.PrepareGaragePackage(source,target);
                var textures=Objects(Run(exporter,packages,"-list",package),"Texture2D")
                    .Where(n=>n.EndsWith("_RGB",StringComparison.OrdinalIgnoreCase)||n.EndsWith("_RGBA",StringComparison.OrdinalIgnoreCase)).ToArray();
                if(textures.Length!=1)throw new InvalidDataException("This decal needs a material mapping. [RS-G06]");
                return(package,textures[0]);
            }
        }
        throw new InvalidDataException("This decal is not compatible with this car. [RS-G04]");
    }
}
