using System.Security.Cryptography;
using System.Security.Cryptography.X509Certificates;
using System.Text;
using System.Text.Json;

namespace Rocket_Swap;

// Recovery for the retired OpenSSL trust-bundle experiment. No new trust is
// installed. Remove only the exact journaled public endpoint block, preserving
// existing roots and unrelated bundle updates.
internal static class OpenSslEndpointTrust
{
    internal static string BundlePath => Path.Combine(Environment.GetFolderPath(Environment.SpecialFolder.CommonProgramFiles), "SSL", "cert.pem");
    private sealed record Entry(string Thumbprint, string Pem, long OriginalLength, string OriginalHash);
    private static byte[] Block(Entry entry) => Encoding.ASCII.GetBytes("\n# === RocketSwap endpoint " + entry.Thumbprint + " begin ===\n" + entry.Pem + "\n# === RocketSwap endpoint " + entry.Thumbprint + " end ===\n");
    private static string Hash(byte[] value) => Convert.ToHexString(SHA256.HashData(value));
    private static void Atomic(string path, byte[] bytes)
    {
        string stage=path+".rocketswap-"+Guid.NewGuid().ToString("N")+".tmp";
        try { using(var file=new FileStream(stage,FileMode.CreateNew,FileAccess.Write,FileShare.None)){file.Write(bytes);file.Flush(true);} if(File.Exists(path)) File.Replace(stage,path,null); else File.Move(stage,path); }
        finally { if(File.Exists(stage))File.Delete(stage); }
    }
    internal static void Recover(string journal,string bundle)
    {
        if(!File.Exists(journal))return;
        Entry entry=JsonSerializer.Deserialize<Entry>(File.ReadAllBytes(journal)) ?? throw new IOException("Invalid OpenSSL recovery journal.");
        using var cert=X509Certificate2.CreateFromPem(entry.Pem);
        if(cert.Thumbprint!=entry.Thumbprint || entry.OriginalLength<0 || entry.OriginalHash.Length!=64)
            throw new IOException("The OpenSSL recovery identity is invalid.");
        byte[] block=Block(entry),data=File.ReadAllBytes(bundle);int at=data.AsSpan().IndexOf(block);
        byte[] restored;
        if(at>=0){
            if(data.AsSpan(at+block.Length).IndexOf(block)>=0)throw new IOException("Duplicate OpenSSL recovery blocks were preserved.");
            restored=data.AsSpan(0,at).ToArray().Concat(data.AsSpan(at+block.Length).ToArray()).ToArray();
        }else if(data.LongLength>=entry.OriginalLength && Hash(data.AsSpan(0,checked((int)entry.OriginalLength)).ToArray())==entry.OriginalHash){
            // Recover a crash during the append, but only when every original
            // byte and the exact partial owned suffix can still be proven.
            var suffix=data.AsSpan(checked((int)entry.OriginalLength));
            if(suffix.Length>block.Length || !block.AsSpan(0,suffix.Length).SequenceEqual(suffix))
                throw new IOException("The OpenSSL trust bundle changed externally; recovery was preserved.");
            restored=data.AsSpan(0,checked((int)entry.OriginalLength)).ToArray();
        }else throw new IOException("The OpenSSL trust bundle changed externally; recovery was preserved.");
        if(!File.ReadAllBytes(bundle).AsSpan().SequenceEqual(data))throw new IOException("The OpenSSL trust bundle changed during recovery.");
        Atomic(bundle,restored);File.Delete(journal);
    }
}
