using System.Text.Json;

namespace Rocket_Swap;

// Bounded troubleshooting counters only: no account IDs, names, URLs, request
// headers or response bodies. Handler fixtures leave this disabled.
internal static class NameProxyStatus
{
    private static readonly object Gate = new();
    private static string? path;
    private static int requests, responses, rewrites, lastResponse;
    private static int epicConnects,epicRequests,launcherBypasses;
    private static string route = "", state = "starting";
    private static string? failure, failureCode;
    private static bool routing;

    internal static void Begin(string directory) {
        lock (Gate) {
            path = Path.Combine(directory, "session-status.json");
            requests = responses = rewrites = lastResponse = 0;
            epicConnects=epicRequests=launcherBypasses=0;
            route = ""; state = "starting"; routing = false; failure = failureCode = null;
            Save();
        }
    }
    internal static void Transport(bool connect,bool launcher) {
        lock(Gate) {
            if(path==null)return;
            if(connect)epicConnects++;else epicRequests++;
            if(launcher)launcherBypasses++;
            Save();
        }
    }
    internal static void Request(string fullUrl) {
        lock (Gate) {
            if (path == null) return;
            requests++;
            route = new Uri(fullUrl).AbsolutePath;
            Save();
        }
    }
    internal static void Response(int code, bool changed) {
        lock (Gate) {
            if (path == null) return;
            responses++; lastResponse = code;
            if (changed) rewrites++;
            Save();
        }
    }
    internal static void Routing(bool active) {
        lock (Gate) {
            if (path == null || (state == "running" && routing == active)) return;
            state = "running"; routing = active; Save();
        }
    }
    // The error type and code only: messages can contain paths.
    internal static void Fail(Exception error) {
        Exception cause = error.GetBaseException();
        lock (Gate) { failure = cause.GetType().Name; failureCode = "0x" + cause.HResult.ToString("X8"); }
    }
    internal static void End() {
        lock (Gate) { if (path != null) { state = "stopped"; routing = false; Save(); path = null; } }
    }
    private static void Save() {
        try {
            string temporary = path + ".tmp";
            File.WriteAllText(temporary, JsonSerializer.Serialize(new {
                state, routingActive = routing, matchedRequests = requests,
                accountResponses = responses, rewrittenResponses = rewrites,
                lastResponseCode = lastResponse, lastAccountRoute = route
                ,epicConnects,epicRequests,launcherBypasses,failure,failureCode
            }));
            File.Move(temporary, path!, overwrite: true);
        } catch (IOException) { } catch (UnauthorizedAccessException) { }
    }
}
