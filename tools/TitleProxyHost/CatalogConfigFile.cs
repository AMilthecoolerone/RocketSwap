using System.Text;

namespace Rocket_Swap;

internal static class CatalogConfigFile
{
    internal static bool IsTransientRead(Exception error) => error is FileNotFoundException ||
        error is IOException && ((error.HResult & 0xffff) is 32 or 33);

    internal static string Read(string path, CancellationToken cancellation = default)
    {
        for (int attempt = 0; ; attempt++) {
            cancellation.ThrowIfCancellationRequested();
            try {
                // A complete snapshot stays readable while the native writer
                // atomically replaces the pathname with its next saved version.
                using var file = new FileStream(path, FileMode.Open, FileAccess.Read,
                    FileShare.ReadWrite | FileShare.Delete);
                using var reader = new StreamReader(file, Encoding.UTF8, true);
                return reader.ReadToEnd();
            } catch (IOException ex) when (IsTransientRead(ex) && attempt < 19) {
                if (cancellation.WaitHandle.WaitOne(50)) cancellation.ThrowIfCancellationRequested();
            }
        }
    }
}
