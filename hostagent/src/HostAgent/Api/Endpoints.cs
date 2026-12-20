using System.Diagnostics;
using HostAgent.Core.Hooks;
using HostAgent.Core.Storage;
using HostAgent.Runtime;
using HostAgent.Sensors;

namespace HostAgent.Api;

/// <summary>
/// The local HTTP API. Bound to loopback only (see config http.listen), so only this PC can call it.
/// The dashboard (wwwroot) and hostctl both use these endpoints; nothing else is privileged.
/// </summary>
public static class Endpoints
{
    public static void Map(WebApplication app)
    {
        var api = app.MapGroup("/api");

        api.MapGet("/health", () => Results.Ok(new { ok = true }));

        api.MapGet("/status", (LiveState live, StreamTracker stream, ConfigHolder config) =>
        {
            var s = live.Current;
            return Results.Ok(new
            {
                state = s.State,
                reason = s.Reason,
                since = s.Since,
                runningGame = s.RunningGame,
                secondsSinceInput = s.SecondsSinceInput,
                streamHostRunning = s.StreamHostRunning,
                stream = new { active = stream.Active, session = stream.Session, last = stream.Last },
                sample = s.LastSample,
                agent = new
                {
                    startedAt = live.StartedAt,
                    pid = Environment.ProcessId,
                    elevated = Environment.IsPrivilegedProcess,
                    version = typeof(Endpoints).Assembly.GetName().Version?.ToString(),
                },
                config = new { path = config.Paths.ConfigFile, loadedAt = config.LoadedAt, error = config.LastError },
            });
        });

        api.MapGet("/series", (Store store, ConfigHolder config, int? minutes) =>
        {
            var m = Math.Clamp(minutes ?? 60, 5, 60 * 24 * 90);
            var useMinuteTable = m > config.Current.Telemetry.RawRetentionHours * 60;
            return Results.Ok(store.Series(DateTimeOffset.UtcNow.AddMinutes(-m), useMinuteTable));
        });

        api.MapGet("/energy", (Store store, int? days) =>
            Results.Ok(store.EnergyByDay(Math.Clamp(days ?? 14, 1, 3650))));

        api.MapGet("/state-changes", (Store store, int? limit) =>
            Results.Ok(store.RecentStateChanges(Math.Clamp(limit ?? 50, 1, 1000))));

        api.MapGet("/sessions", (Store store, int? limit) =>
            Results.Ok(store.RecentSessions(Math.Clamp(limit ?? 20, 1, 500))));

        api.MapGet("/sensors", (LhmSensors sensors) => Results.Ok(sensors.Dump()));

        // Called by `hostctl hook <start|stop|resume|pause>` from Vibepollo's global prep/state commands.
        api.MapPost("/hooks", (HookEvent e, StreamTracker stream, Store store, ILogger<StreamTracker> log) =>
        {
            stream.Apply(e);
            store.AddHookEvent(e);
            log.LogInformation("Hook {Kind}: client={Client} app={App} status={Status} {W}x{H}@{Fps}",
                e.Kind, e.ClientName, e.AppName, e.AppStatus, e.Width, e.Height, e.Fps);
            return Results.NoContent();
        });

        // Lets `hostctl stop` end the agent cleanly (loopback only, like everything else).
        api.MapPost("/shutdown", (IHostApplicationLifetime lifetime) =>
        {
            lifetime.StopApplication();
            return Results.Accepted();
        });
    }
}
