using System.Collections;
using HostAgent.Core.Config;
using HostAgent.Core.Games;
using HostAgent.Core.Hooks;
using HostAgent.Core.State;
using HostAgent.Core.Storage;
using HostAgent.Core.Telemetry;

namespace HostAgent.Tests;

public class StateRulesTests
{
    private static readonly TimeSpan IdleAfter = TimeSpan.FromMinutes(10);

    [Fact]
    public void Streaming_beats_a_running_game_and_recent_input()
    {
        var s = StateRules.Evaluate(new StateInputs(true, "Call of Duty Black Ops III", TimeSpan.Zero), IdleAfter);
        Assert.Equal(HostState.Streaming, s);
    }

    [Fact]
    public void Game_without_stream_is_local_gaming_even_with_no_input()
    {
        var s = StateRules.Evaluate(new StateInputs(false, "Game", TimeSpan.FromHours(2)), IdleAfter);
        Assert.Equal(HostState.LocalGaming, s);
    }

    [Theory]
    [InlineData(30, HostState.LocalUse)]
    [InlineData(599, HostState.LocalUse)]
    [InlineData(600, HostState.Idle)]
    [InlineData(5000, HostState.Idle)]
    public void Input_age_decides_between_local_use_and_idle(int seconds, HostState expected)
    {
        var s = StateRules.Evaluate(new StateInputs(false, null, TimeSpan.FromSeconds(seconds)), IdleAfter);
        Assert.Equal(expected, s);
    }
}

public class EnergyMathTests
{
    [Fact]
    public void Watts_times_time()
    {
        // 300 W for 12 s = 1 Wh.
        Assert.Equal(1.0, EnergyMath.EnergyWh(100, 200, 12, 10)!.Value, 6);
    }

    [Fact]
    public void Long_gaps_are_capped_at_twice_the_interval()
    {
        // PC hibernated for an hour: count only 2 x 5 s, not 3600 s.
        Assert.Equal(360.0 * 10 / 3600, EnergyMath.EnergyWh(60, 300, 3600, 5)!.Value, 6);
    }

    [Fact]
    public void Missing_sensor_counts_as_zero_but_both_missing_is_null()
    {
        Assert.Equal(200.0 * 18 / 3600, EnergyMath.EnergyWh(null, 200, 18, 30)!.Value, 6);
        Assert.Null(EnergyMath.EnergyWh(null, null, 18, 30));
    }
}

public class ConfigTests
{
    [Fact]
    public void Empty_file_gives_defaults()
    {
        var c = ConfigLoader.Parse("");
        Assert.Equal("http://127.0.0.1:47800", c.Http.Listen);
        Assert.Equal(5, c.Telemetry.IntervalSeconds[HostState.Streaming]);
        Assert.Equal(600, c.State.IdleAfterSeconds);
    }

    [Fact]
    public void Partial_file_keeps_other_defaults_and_fills_missing_states()
    {
        var c = ConfigLoader.Parse("""
            telemetry:
              intervalSeconds:
                LocalGaming: 0
            """);
        Assert.Equal(0, c.Telemetry.IntervalSeconds[HostState.LocalGaming]);
        Assert.Equal(5, c.Telemetry.IntervalSeconds[HostState.Streaming]);
        Assert.Equal(15, c.Telemetry.IntervalSeconds[HostState.Idle]);
        Assert.Equal(24, c.Telemetry.RawRetentionHours);
    }

    [Fact]
    public void Silly_values_are_clamped()
    {
        var c = ConfigLoader.Parse("""
            state: { checkSeconds: 0, idleAfterSeconds: 1 }
            telemetry: { intervalSeconds: { Streaming: 99999 } }
            """);
        Assert.Equal(1, c.State.CheckSeconds);
        Assert.Equal(30, c.State.IdleAfterSeconds);
        Assert.Equal(3600, c.Telemetry.IntervalSeconds[HostState.Streaming]);
    }

    [Fact]
    public void The_repo_config_file_parses()
    {
        var path = Path.Combine(AgentPaths.Resolve(AppContext.BaseDirectory).Home, "config", "hostagent.yaml");
        Assert.True(File.Exists(path), path);
        var c = ConfigLoader.Load(path);
        Assert.Contains("steam.exe", c.Games.IgnoreExecutables);
    }
}

public class HookTests
{
    [Fact]
    public void Reads_apollo_variables()
    {
        var e = HookEvent.FromEnvironment(HookKind.Start, new Hashtable
        {
            ["APOLLO_CLIENT_NAME"] = "Steam Deck",
            ["APOLLO_CLIENT_WIDTH"] = "1280",
            ["APOLLO_CLIENT_HEIGHT"] = "800",
            ["APOLLO_CLIENT_FPS"] = "90",
            ["APOLLO_CLIENT_HDR"] = "true",
            ["APOLLO_APP_NAME"] = "Steam Big Picture",
        });
        Assert.Equal("Steam Deck", e.ClientName);
        Assert.Equal((1280, 800, 90), (e.Width, e.Height, e.Fps));
        Assert.True(e.Hdr);
        Assert.Equal("Steam Big Picture", e.AppName);
        Assert.True(e.MeansStreamActive);
    }

    [Fact]
    public void Falls_back_to_sunshine_names_and_tolerates_junk()
    {
        var e = HookEvent.FromEnvironment(HookKind.Pause, new Hashtable
        {
            ["SUNSHINE_CLIENT_WIDTH"] = "3840",
            ["APOLLO_CLIENT_FPS"] = "not-a-number",
            ["APOLLO_CLIENT_HDR"] = "",
        });
        Assert.Equal(3840, e.Width);
        Assert.Null(e.Fps);
        Assert.Null(e.Hdr);
        Assert.False(e.MeansStreamActive);
    }

    [Theory]
    [InlineData("start", HookKind.Start)]
    [InlineData("PAUSE", HookKind.Pause)]
    public void Parses_kinds(string text, HookKind expected)
    {
        Assert.True(HookEvent.TryParseKind(text, out var k));
        Assert.Equal(expected, k);
    }

    [Fact]
    public void Rejects_unknown_kinds() => Assert.False(HookEvent.TryParseKind("explode", out _));

    [Fact]
    public void Tracker_follows_start_pause_resume_stop()
    {
        var t = new StreamTracker();
        t.Apply(new HookEvent { Kind = HookKind.Start, ClientName = "TV" });
        Assert.True(t.Active);
        t.Apply(new HookEvent { Kind = HookKind.Pause });
        Assert.False(t.Active);
        Assert.Equal("TV", t.Session?.ClientName); // app still running, client away
        t.Apply(new HookEvent { Kind = HookKind.Resume });
        Assert.True(t.Active);
        t.Apply(new HookEvent { Kind = HookKind.Stop });
        Assert.False(t.Active);
        Assert.Null(t.Session);
    }

    [Fact]
    public void Tracker_clears_stale_state()
    {
        var t = new StreamTracker();
        Assert.False(t.ClearIfActive());
        t.Apply(new HookEvent { Kind = HookKind.Start });
        Assert.True(t.ClearIfActive());
        Assert.False(t.Active);
    }
}

public class SteamLibrariesTests
{
    [Fact]
    public void Parses_library_paths_from_vdf()
    {
        const string vdf = """
            "libraryfolders"
            {
                "0" { "path"		"C:\\Program Files (x86)\\Steam" "label" "" }
                "1" { "path"		"D:\\SteamLibrary" }
            }
            """;
        Assert.Equal([@"C:\Program Files (x86)\Steam", @"D:\SteamLibrary"], SteamLibraries.ParseLibraryFolders(vdf));
    }

    [Fact]
    public void Names_the_game_from_its_folder()
    {
        string[] folders = [@"D:\SteamLibrary\steamapps\common"];
        Assert.Equal("Call of Duty Black Ops III", SteamLibraries.GameNameFor(
            @"D:\SteamLibrary\steamapps\common\Call of Duty Black Ops III\BlackOps3.exe", folders));
        Assert.Equal("Call of Duty Black Ops III", SteamLibraries.GameNameFor(
            @"d:\steamlibrary\STEAMAPPS\common\Call of Duty Black Ops III\bin\x.exe", folders));
        Assert.Null(SteamLibraries.GameNameFor(@"C:\Windows\explorer.exe", folders));
        Assert.Null(SteamLibraries.GameNameFor(@"D:\SteamLibrary\steamapps\commonX\a.exe", folders));
    }
}

public sealed class StoreTests : IDisposable
{
    private readonly string _db = Path.Combine(Path.GetTempPath(), $"hostagent-test-{Guid.NewGuid():N}.db");
    private readonly Store _store;

    public StoreTests() => _store = new Store(_db);

    private static Sample At(DateTimeOffset t, HostState s, double cpu, double gpu, double wh) =>
        new(t, s, new SensorReading(cpu, gpu, 10, 20, 40, 50, 8000), new SelfReading(0.1, 40, 30), 5, wh);

    [Fact]
    public void Samples_energy_sessions_and_rollup()
    {
        var t0 = new DateTimeOffset(2026, 12, 20, 15, 0, 0, TimeSpan.Zero);
        _store.AddHookEvent(new HookEvent { Kind = HookKind.Start, At = t0, ClientName = "Deck", Width = 1280, Height = 800, Fps = 60 });
        _store.AddSample(At(t0.AddSeconds(5), HostState.Streaming, 60, 240, 2.0));
        _store.AddSample(At(t0.AddSeconds(10), HostState.Streaming, 60, 240, 3.0));
        _store.AddHookEvent(new HookEvent { Kind = HookKind.Stop, At = t0.AddSeconds(12) });
        _store.AddSample(At(t0.AddSeconds(70), HostState.Idle, 20, 30, 1.0));

        var session = Assert.Single(_store.RecentSessions(10));
        Assert.Equal("Deck", session.Client);
        Assert.Equal(5.0, session.EnergyWh, 6);         // only samples while the session was open
        Assert.NotNull(session.Ended);

        var energy = _store.EnergyByDay(3650);
        Assert.Equal(5.0, energy.Where(e => e.State == "Streaming").Sum(e => e.EnergyWh), 6);
        Assert.Equal(1.0, energy.Where(e => e.State == "Idle").Sum(e => e.EnergyWh), 6);

        _store.RollupAndPrune(t0.AddMinutes(5), rawRetentionHours: 24, minuteRetentionDays: 3650);
        var minutes = _store.Series(t0.AddMinutes(-1), useMinuteTable: true);
        Assert.Equal(2, minutes.Count);
        Assert.Equal("Streaming", minutes[0].State);
        Assert.Equal(240, minutes[0].GpuW);

        // Raw retention: everything is older than 1 hour relative to "now" two hours later.
        _store.RollupAndPrune(t0.AddHours(2), rawRetentionHours: 1, minuteRetentionDays: 3650);
        Assert.Empty(_store.Series(t0.AddMinutes(-1), useMinuteTable: false));
        Assert.Equal(2, _store.Series(t0.AddMinutes(-1), useMinuteTable: true).Count);
    }

    public void Dispose()
    {
        _store.Dispose();
        Microsoft.Data.Sqlite.SqliteConnection.ClearAllPools();
        foreach (var f in new[] { _db, _db + "-wal", _db + "-shm" })
            try { File.Delete(f); } catch { /* temp file */ }
    }
}
