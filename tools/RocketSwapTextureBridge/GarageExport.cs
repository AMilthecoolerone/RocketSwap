using System.Diagnostics;
using System.Text.Json;
namespace RocketSwap.Textures;

internal static class GarageExport
{
    // Only preview copies are prepared. Live game packages are opened read-only.
    public static object Prepare(JsonElement job)
    {
        string cooked = Path.GetFullPath(job.GetProperty("cookedDir").GetString()!);
        string cache = Path.GetFullPath(job.GetProperty("cacheDir").GetString()!);
        string exporter = Path.GetFullPath(job.GetProperty("exporterPath").GetString()!);
        int bodyId = job.GetProperty("bodyId").GetInt32();
        string catalogDir=job.TryGetProperty("catalogDir",out var catalogValue)?Path.GetFullPath(catalogValue.GetString()!):Path.Combine(AppContext.BaseDirectory,"assets");
        int decalId = job.TryGetProperty("decalId", out var decalValue) ? decalValue.GetInt32() : 0;
        int wheelId = job.TryGetProperty("wheelId", out var wheelValue) ? wheelValue.GetInt32() : 376;
        var wheel = wheelId switch {
            376 => ("Startup.upk", "WHEEL_Star_SM", "OEM_D"),
            363 => ("WHEEL_Caliber_SF.upk", "WHEEL_Dieci_SM", "Dieci_D"),
            _ => throw new InvalidDataException("This wheel is not ready for the garage yet. [RS-G04]")
        };
        var body = bodyId switch {
            23 => ("Body_Octane_SF.upk", "Body_Octane_PremiumSkin_SK", "Startup.upk", "Chasis_Pepe_D", "Pepe_Body_D"),
            403 => ("Body_MuscleCar_SF.upk", "Body_MuscleCar_SK", "Body_MuscleCar_SF.upk", "MuscleCar_Chassis_D", "MuscleCar_Body_D"),
            4284 => ("body_grain_SF.upk", "Body_Grain_SK", "body_grain_SF.upk", "Chassis_Grain_D", "Body_Grain_D"),
            _ => (GarageDiscovery.CatalogPackage(catalogDir,bodyId), "", "", "", "")
        };
        var gameStamp = File.GetLastWriteTimeUtc(Path.Combine(cooked,"Startup.upk")).Ticks;
        string root = Path.Combine(cache, "v1-" + gameStamp + "-" + File.GetLastWriteTimeUtc(Path.Combine(cooked,body.Item1)).Ticks);
        string packages = Path.Combine(root,"packages");
        string models = Path.Combine(root,"models");
        string textures = Path.Combine(root,"textures");
        Directory.CreateDirectory(packages);
        foreach (string name in new[]{"Startup.upk",body.Item1,wheel.Item1}.Distinct())
        {
            string source=Path.Combine(cooked,name), target=Path.Combine(packages,name);
            if (!File.Exists(target) || File.GetLastWriteTimeUtc(target) < File.GetLastWriteTimeUtc(source))
                DecalPatcher.PrepareGaragePackage(source,target);
        }
        string bodyMaskName=bodyId switch {23=>"Pepe_Body_BlankSkin",403=>"MuscleCar_BlankSkin",4284=>"Body_Grain_BlankSkin",_=>""};
        int[] materialRoles=bodyId==403?new[]{1,3,0,4}:new[]{0,1};
        if(body.Item2.Length==0){
            string profilePath=Path.Combine(root,Path.GetFileNameWithoutExtension(body.Item1)+"-profile-v1.json");
            GarageDiscovery.BodyProfile? profile=null;
            if(File.Exists(profilePath))try{profile=JsonSerializer.Deserialize<GarageDiscovery.BodyProfile>(File.ReadAllText(profilePath));}catch(JsonException){}
            profile ??= GarageDiscovery.Discover(exporter,packages,body.Item1);
            File.WriteAllText(profilePath,JsonSerializer.Serialize(profile));
            body=(profile.Package,profile.Mesh,profile.Package,profile.Chassis,profile.Diffuse);
            bodyMaskName=profile.Mask;materialRoles=profile.Roles;
        }
        string Export(string package,string name,string type)
        {
            string output=Path.Combine(models,Path.GetFileNameWithoutExtension(package),type,name+".gltf");
            if(File.Exists(output))return output;
            var start=new ProcessStartInfo(exporter){UseShellExecute=false,CreateNoWindow=true,RedirectStandardOutput=true,RedirectStandardError=true,WorkingDirectory=root};
            foreach(string arg in new[]{"-export","-gltf","-notex","-noanim","-game=rocketleague","-path="+packages,"-out="+models,package,name})start.ArgumentList.Add(arg);
            using var process=Process.Start(start) ?? throw new IOException("Garage helper unavailable. [RS-G01]");
            var stdout=process.StandardOutput.ReadToEndAsync();var stderr=process.StandardError.ReadToEndAsync();
            if(!process.WaitForExit(45000)){process.Kill(true);throw new IOException("Garage preparation timed out. [RS-G01]");}
            Task.WaitAll(stdout,stderr);
            if(!File.Exists(output))throw new IOException("The game model could not be prepared. [RS-G03]");
            return output;
        }
        string model=Export(body.Item1,body.Item2,"SkeletalMesh3");
        string wheels=Export(wheel.Item1,wheel.Item2,"StaticMesh3");
        string Image(string name)=>Path.Combine(textures,name+".png");
        if(!File.Exists(Image(body.Item4)) || !File.Exists(Image(body.Item5)))
            DecalPatcher.ExportGarageTextures(Path.Combine(cooked,body.Item3),cooked,textures,new[]{body.Item4,body.Item5});
        if(!File.Exists(Image(body.Item4)) || !File.Exists(Image(body.Item5)))
            DecalPatcher.ExportGarageTextures(Path.Combine(cooked,"Startup.upk"),cooked,textures,new[]{body.Item4,body.Item5});
        if(!File.Exists(Image(wheel.Item3)))DecalPatcher.ExportGarageTextures(Path.Combine(cooked,wheel.Item1),cooked,textures,new[]{wheel.Item3});
        foreach(string name in new[]{body.Item4,body.Item5,wheel.Item3})
            if(!File.Exists(Image(name)))throw new IOException("A car texture could not be prepared. [RS-G02]");
        string decalTexture="";
        if(!File.Exists(Image(bodyMaskName)))
            DecalPatcher.ExportGarageTextures(Path.Combine(cooked,body.Item3),cooked,textures,new[]{bodyMaskName});
        if(!File.Exists(Image(bodyMaskName)))
            DecalPatcher.ExportGarageTextures(Path.Combine(cooked,"Startup.upk"),cooked,textures,new[]{bodyMaskName});
        if(!File.Exists(Image(bodyMaskName)))throw new IOException("Body color mask unavailable. [RS-G02]");
        if(decalId!=0)
        {
            var skin=GarageDiscovery.Decal(catalogDir,bodyId,decalId,exporter,packages,cooked);
            string name=skin.Texture;
            if(!File.Exists(Image(name)))DecalPatcher.ExportGarageTextures(Path.Combine(cooked,skin.Package),cooked,textures,new[]{name});
            if(!File.Exists(Image(name)))throw new IOException("Decal texture unavailable. [RS-G02]");
            decalTexture=Image(name);
        }
        // Renderer roles: chassis=0, paint=1, wheel=2, trim=3, glass=4.
        // Dominus uses four sections; Octane and Fennec use chassis then paint.
        bool partPaintSupported=bodyId==23||bodyId==403||bodyId==4284;
        return new {success=true,model,wheels,materialRoles,partPaintSupported,chassisTexture=Image(body.Item4),bodyTexture=Image(body.Item5),bodyMaskTexture=Image(bodyMaskName),wheelTexture=Image(wheel.Item3),decalTexture,message="Car prepared."};
    }
}
