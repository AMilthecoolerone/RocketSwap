using Rocket_Swap;
TimeSpan? absent = null;
void Check(bool running, int seconds, bool expected) {
    if (GameSessionGuard.ClosedForGracePeriod(running, TimeSpan.FromSeconds(seconds), ref absent) != expected)
        throw new Exception($"Unexpected cleanup decision at {seconds}s");
}
Check(true, 0, false);
Check(false, 1, false);
Check(false, 19, false);
Check(true, 20, false); // transient process gap / restart
Check(false, 21, false);
Check(false, 40, false);
Check(false, 41, true);
Check(true, 42, false); // a new running process blocks cleanup again
// The game never ran during the RocketSwap session: a 5-second check is enough.
TimeSpan? shortAbsent = null;
var shortGrace = TimeSpan.FromSeconds(5);
if (GameSessionGuard.ClosedForGracePeriod(false, TimeSpan.FromSeconds(0), ref shortAbsent, shortGrace) ||
    GameSessionGuard.ClosedForGracePeriod(false, TimeSpan.FromSeconds(4), ref shortAbsent, shortGrace) ||
    !GameSessionGuard.ClosedForGracePeriod(false, TimeSpan.FromSeconds(5), ref shortAbsent, shortGrace) ||
    GameSessionGuard.ClosedForGracePeriod(true, TimeSpan.FromSeconds(6), ref shortAbsent, shortGrace))
    throw new Exception("Unexpected short-grace cleanup decision");
Console.WriteLine("PASS: no cleanup while running or during a short process gap; cleanup only after 20 seconds continuously closed, or 5 seconds when the game never ran.");
