using HostAgent.Core.State;

namespace HostAgent.Core.Config;

/// <summary>Root of config/hostagent.yaml. Every property has a default, so a partial file is fine.</summary>
public sealed class AgentConfig
{
    public HttpSection Http { get; set; } = new();
    public StateSection State { get; set; } = new();
    public TelemetrySection Telemetry { get; set; } = new();
    public GamesSection Games { get; set; } = new();
    public VibepolloSection Vibepollo { get; set; } = new();

    /// <summary>Clamp values into safe ranges so a typo can't make the agent spin or stop sampling forever.</summary>
    public AgentConfig Normalize()
    {
        State.CheckSeconds = Math.Clamp(State.CheckSeconds, 1, 60);
        State.IdleAfterSeconds = Math.Clamp(State.IdleAfterSeconds, 30, 24 * 3600);
        Telemetry.RawRetentionHours = Math.Clamp(Telemetry.RawRetentionHours, 1, 24 * 14);
        Telemetry.MinuteRetentionDays = Math.Clamp(Telemetry.MinuteRetentionDays, 1, 3650);

        foreach (var state in Enum.GetValues<HostState>())
        {
            if (!Telemetry.IntervalSeconds.TryGetValue(state, out var seconds))
                Telemetry.IntervalSeconds[state] = TelemetrySection.DefaultInterval(state);
            else if (seconds != 0)
                Telemetry.IntervalSeconds[state] = Math.Clamp(seconds, 1, 3600);
        }
        return this;
    }
}

public sealed class HttpSection
{
    public string Listen { get; set; } = "http://127.0.0.1:47800";
}

public sealed class StateSection
{
    public int CheckSeconds { get; set; } = 5;
    public int IdleAfterSeconds { get; set; } = 600;
}

public sealed class TelemetrySection
{
    /// <summary>Seconds between sensor reads per state. 0 means "don't read sensors in this state".</summary>
    public Dictionary<HostState, int> IntervalSeconds { get; set; } = new()
    {
        [HostState.Streaming] = 5,
        [HostState.LocalGaming] = 30,
        [HostState.LocalUse] = 30,
        [HostState.Idle] = 15,
    };

    public int RawRetentionHours { get; set; } = 24;
    public int MinuteRetentionDays { get; set; } = 90;

    public static int DefaultInterval(HostState state) => state switch
    {
        HostState.Streaming => 5,
        HostState.Idle => 15,
        _ => 30,
    };
}

public sealed class GamesSection
{
    public List<string> ExtraGameFolders { get; set; } = [];

    public List<string> IgnoreExecutables { get; set; } =
    [
        "steam.exe", "steamwebhelper.exe", "steamerrorreporter.exe", "steamerrorreporter64.exe",
        "UnityCrashHandler64.exe", "CrashReportClient.exe",
    ];
}

public sealed class VibepolloSection
{
    public string ProcessName { get; set; } = "sunshine";
}
